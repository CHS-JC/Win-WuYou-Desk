// The ways of windows that are given other places and sizes together (ui/stage_slide.cpp). One that comes to another place
// and grows there goes there first, as large as it is, and then opens up; one that shrinks is drawn in first, and then goes.
// In one movement its corner and its size changed at once, and what it shows was seen to tremble. The two steps overlap a
// little, so that nothing stands still in between, and those beside it keep to them: what only grows does so in the second,
// what only shrinks in the first. Across, though, an edge that is to stay where it is does so all the time: a window at the
// right that becomes as wide as the screen opens up to the left, and does not first go there and then come back. So does the
// bottom edge: one that makes room above it for another is only drawn in from the top.
#pragma once

#include "ui/stage_arrange.h"
#include "ui/stage_motion.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace wuyou {

struct StageWay {
    static constexpr float kOverlap = 0.1f; // of the time, on either side of `share`
    static constexpr double kLonger = 1.3;   // two steps take that much longer than one movement
    static constexpr LONG kLeastPx = 24;     // less is no step of its own

    enum class Ahead { None, Across, Down };

    bool two = false;
    float share = 0.5f; // of the time, for the first
    Ahead ahead = Ahead::None; // in one movement: this direction goes a little before the other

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
    // In two steps its far edge would go past where it is to be, or the other way first.
    bool Detours() const
    {
        const LONG between = grows > 0 ? goes : grows, all = goes + grows;
        return Both() && (between < std::min<LONG>(0, all) - StageWay::kLeastPx || between > std::max<LONG>(0, all) + StageWay::kLeastPx);
    }
    // Down: drawn in from the top, with its bottom edge where it is.
    bool MakesRoom() const { return Both() && grows < 0 && std::abs(goes + grows) <= StageWay::kLeastPx; }
    bool OneStep(bool across) const { return across ? Detours() : MakesRoom(); }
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
        for (const bool across : {true, false}) {
            const detail::StageAxis a = across ? detail::StageAcross(w) : detail::StageDown(w);
            if (a.OneStep(across)) { // one step: as it opens up, or is drawn in
                LONG& only = a.grows < 0 ? first : second;
                only = std::max({only, std::abs(a.grows), std::abs(a.goes)});
                continue;
            }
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

// Windows that change places would lie over each other on the way there: where one direction going before the other keeps them
// apart, or all but, it does. Both take the same time as ever.
inline RECT StageWayAt(const StageFromTo& w, const StageWay& way, float t);
inline StageWay::Ahead StageApart(std::span<const StageFromTo> all)
{
    const auto over = [&](StageWay::Ahead ahead) { // the most any two of them lie over each other, px
        StageWay way;
        way.ahead = ahead;
        double most = 0;
        for (int step = 1; step < 24; ++step)
            for (size_t i = 0; i < all.size(); ++i)
                for (size_t j = i + 1; j < all.size(); ++j) {
                    const RECT a = StageWayAt(all[i], way, float(step) / 24), b = StageWayAt(all[j], way, float(step) / 24);
                    if (RECT both{}; IntersectRect(&both, &a, &b))
                        most = std::max(most, double(both.right - both.left) * double(both.bottom - both.top));
                }
        return most;
    };
    constexpr double kLeastPx = 64;
    const double none = all.size() < 2 ? 0 : over(StageWay::Ahead::None);
    if (none < kLeastPx)
        return StageWay::Ahead::None;
    const double across = over(StageWay::Ahead::Across), down = over(StageWay::Ahead::Down);
    if (std::min(across, down) * 2 > none)
        return StageWay::Ahead::None;
    return across <= down ? StageWay::Ahead::Across : StageWay::Ahead::Down;
}

// Its right edge stays where it is, or all but, and the left one goes: what it shows stays with the right one.
inline bool StageStaysRight(const RECT& from, const RECT& to)
{
    const LONG far_ = std::abs(to.right - from.right), near_ = std::abs(to.left - from.left);
    return far_ <= StageWay::kLeastPx && near_ > std::max(StageWay::kLeastPx, 4 * far_);
}

// A window that changes its size on its way is seen as it was, then as it is in its new size: the one or the other, never both.
// The same text in two places, one shining through the other, is noticed even for a moment.
// The new look comes once it fills what is seen of the window, or all but: laid over the middle of a larger one, it would be a
// window within a window. Where the old look no longer reaches, though, it comes at once.
inline constexpr float kStageCovers = 0.9f;

// How much of `at` a look `has` large covers, the side that is worse off. One never large enough for `to` is as good as it gets.
inline float StageCover(const SIZE& has, const SIZE& at, const SIZE& to)
{
    const auto part = [](LONG h, LONG a, LONG t) { return a <= h || h < t - t / 32 ? 1.f : float(h) / float(a); };
    return std::min(part(has.cx, at.cx, to.cx), part(has.cy, at.cy, to.cy));
}

inline bool StageLookDue(const SIZE& had, const SIZE& at, const SIZE& to)
{
    return at.cx > had.cx + 1 || at.cy > had.cy + 1 || StageCover(to, at, to) >= kStageCovers;
}

// Is the new look, there by now, seen over the old one? One that gets wider and lower at once has to have it early, yet not
// before it covers the old one.
inline bool StageLookOver(const SIZE& has, const SIZE& at, const SIZE& to) { return StageCover(has, at, to) >= kStageCovers; }

// An app built on Chromium puts its window, which has the place `had`, into the work area once that is another one, no larger
// than it: is it there? (It counts without the last pixel.)
inline bool StagePulled(const RECT& is, const RECT& had, const RECT& work)
{
    const LONG w = std::min(had.right - had.left, work.right - work.left), h = std::min(had.bottom - had.top, work.bottom - work.top);
    const LONG x = std::max(work.left, std::min(had.left, work.right - w)), y = std::max(work.top, std::min(had.top, work.bottom - h));
    const auto near2 = [](LONG a, LONG b) { return std::abs(a - b) <= 2; };
    return near2(is.left, x) && near2(is.top, y) && near2(is.right, x + w) && near2(is.bottom, y + h);
}

// Where it is at `t` (0..1) of its time.
inline RECT StageWayAt(const StageFromTo& w, const StageWay& way, float t)
{
    if (!way.two) {
        const float e = StageSlideEase(t);
        if (way.ahead == StageWay::Ahead::None)
            return StageRectAt(w.from, w.to, e);
        t = std::clamp(t, 0.f, 1.f);
        const float late = StageSlideEase(t - 0.8f * t * (1 - t)); // sets off slowly, arrives with the other
        const RECT x = StageRectAt(w.from, w.to, way.ahead == StageWay::Ahead::Across ? e : late),
                   y = StageRectAt(w.from, w.to, way.ahead == StageWay::Ahead::Across ? late : e);
        return RECT{x.left, y.top, x.right, y.bottom};
    }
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
    if (x.OneStep(true))
        goes = grows;
    const LONG left = at(w.from.left, x.goes, goes), wide = at(w.from.right - w.from.left, x.grows, grows);
    pace(y, x, goes, grows);
    if (y.OneStep(false))
        goes = grows;
    const LONG top = at(w.from.top, y.goes, goes), tall = at(w.from.bottom - w.from.top, y.grows, grows);
    return RECT{left, top, left + wide, top + tall};
}

// Turned on its way, a window does not stop where it is: what it had of its old movement runs out within a moment, on top of
// the new one. Never past where it was going, nor past where it goes now.
struct StageCarry {
    static constexpr double kMostMs = 140;
    static constexpr double kLeast = 0.15; // px a ms: slower, nobody sees it stop

    std::array<double, 4> speed{}, ms{}; // of its left, top, width, height

    double Of(size_t i, double t) const
    {
        const double left = ms[i] > 0 && t >= 0 && t < ms[i] ? 1 - t / ms[i] : 0;
        return speed[i] * t * left * left;
    }
    RECT On(const RECT& r, double t) const // t: ms since it was turned
    {
        const auto by = [&](size_t i) { return LONG(std::lround(Of(i, t))); };
        const LONG left = r.left + by(0), top = r.top + by(1);
        return RECT{left, top, left + (r.right - r.left) + by(2), top + (r.bottom - r.top) + by(3)};
    }
};

// was: where it was `ms` before `is`; old, to: where it was going, and goes now.
inline StageCarry StageCarryOf(const RECT& was, const RECT& is, double ms, const RECT& old, const RECT& to)
{
    const auto parts = [](const RECT& r) { return std::array<double, 4>{double(r.left), double(r.top), double(r.right - r.left), double(r.bottom - r.top)}; };
    const std::array<double, 4> a = parts(was), b = parts(is), had = parts(old), wants = parts(to);
    StageCarry c;
    for (size_t i = 0; i < 4 && ms > 0; ++i) {
        const double v = (b[i] - a[i]) / ms, on = wants[i] - b[i];
        const bool same = v * on > 0;
        const double room = same ? 0.5 * std::abs(on) : v * (had[i] - b[i]) > 0 ? 0.8 * std::abs(had[i] - b[i]) : 0;
        if (std::abs(v) < StageCarry::kLeast || room < 1)
            continue;
        c.speed[i] = v;
        c.ms[i] = std::min(StageCarry::kMostMs, room * 6.75 / std::abs(v)); // (it gets no further than 4/27 of speed times time)
    }
    return c;
}

} // namespace wuyou
