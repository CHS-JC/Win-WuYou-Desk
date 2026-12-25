// The ways of windows that are given other places and sizes together (ui/stage_slide.cpp). One that comes to another place
// and grows there goes there first, as large as it is, and then opens up; one that shrinks is drawn in first, and then goes.
// In one movement its corner and its size changed at once, and what it shows was seen to tremble. The two steps overlap a
// little, so that nothing stands still in between, and those beside it keep to them: what only grows does so in the second,
// what only shrinks in the first.
#pragma once

#include "ui/stage_arrange.h"
#include "ui/stage_motion.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <span>

namespace wuyou {

struct StageWay {
    static constexpr float kOverlap = 0.1f; // of the time, on either side of `share`
    static constexpr double kLonger = 1.3;   // two steps take that much longer than one movement
    static constexpr LONG kLeastPx = 24;     // less is no step of its own

    bool two = false;
    float share = 0.5f; // of the time, for the first

    // How far each step is, 0..1, at `t` of the whole time.
    float First(float t) const
    {
        const float left = 1 - std::clamp(t / (share + kOverlap), 0.f, 1.f);
        return 1 - left * left * left * (4 - 3 * left);
    }
    float Second(float t) const { return StageSlideEase((t - (share - kOverlap)) / (1 - share + kOverlap)); }
};

struct StageFromTo {
    RECT from{}, to{};
};

namespace detail {

// One direction, across or down: how far its near edge goes, and how much longer it gets.
struct StageAxis {
    LONG goes = 0, grows = 0;
    bool Both() const { return std::abs(goes) > StageWay::kLeastPx && std::abs(grows) > StageWay::kLeastPx; }
};
inline StageAxis StageAcross(const StageFromTo& w) { return {w.to.left - w.from.left, (w.to.right - w.to.left) - (w.from.right - w.from.left)}; }
inline StageAxis StageDown(const StageFromTo& w) { return {w.to.top - w.from.top, (w.to.bottom - w.to.top) - (w.from.bottom - w.from.top)}; }

} // namespace detail

// All that set off together have the same way. The longer of the two steps gets more of the time.
inline StageWay StageWayOf(std::span<const StageFromTo> all)
{
    StageWay way;
    LONG first = 0, second = 0;
    for (const StageFromTo& w : all)
        for (const detail::StageAxis& a : {detail::StageAcross(w), detail::StageDown(w)}) {
            way.two |= a.Both();
            first = std::max(first, std::abs(a.grows < 0 ? a.grows : a.goes));
            second = std::max(second, std::abs(a.grows < 0 ? a.goes : a.grows));
        }
    if (way.two) {
        const float a = std::sqrt(float(first)), b = std::sqrt(float(second));
        way.share = std::clamp(a / std::max(1.f, a + b), 0.3f, 0.6f);
    }
    return way;
}

// Where it is at `t` (0..1) of its time.
inline RECT StageWayAt(const StageFromTo& w, const StageWay& way, float t)
{
    if (!way.two)
        return StageRectAt(w.from, w.to, StageSlideEase(t));
    if (t >= 1)
        return w.to;
    const float whole = StageSlideEase(t), first = way.First(t), second = way.Second(t);
    const detail::StageAxis x = detail::StageAcross(w), y = detail::StageDown(w);
    // One that only goes in this direction does so with what it does in the other.
    const auto pace = [&](const detail::StageAxis& a, const detail::StageAxis& other, float& goes, float& grows) {
        const LONG by = a.grows ? a.grows : other.grows;
        goes = by > 0 ? first : by < 0 ? second : whole;
        grows = by > 0 ? second : by < 0 ? first : whole;
    };
    const auto at = [](LONG from, LONG by, float e) { return from + LONG(std::lround(float(by) * e)); };
    float goes = 0, grows = 0;
    pace(x, y, goes, grows);
    const LONG left = at(w.from.left, x.goes, goes), wide = at(w.from.right - w.from.left, x.grows, grows);
    pace(y, x, goes, grows);
    const LONG top = at(w.from.top, y.goes, goes), tall = at(w.from.bottom - w.from.top, y.grows, grows);
    return RECT{left, top, left + wide, top + tall};
}

} // namespace wuyou
