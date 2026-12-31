// Where the windows of a set lie on the stage: beside each other, none over another. The stage is cut into
// columns of windows one above the other (or rows of windows beside each other); of all such cuts the one that
// suits the windows best is taken: their shapes, how large they are against each other, the least size each
// accepts, and where they are already, so that nothing crosses the screen without need.
#pragma once

#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <optional>
#include <span>
#include <vector>

namespace wuyou {

struct StageTile {
    SIZE own{};         // its own size, px
    SIZE least{};       // the smallest it is known to accept (0: not known)
    bool fixed = false; // it cannot be sized: it keeps its size, in the middle of its place
    POINT at{};         // where its middle is, or is wanted
    SIZE most{};        // the largest it is known to accept (0: any)
};

namespace stage_arrange {

struct Want {
    double share = 1; // against the others
    double least = 0; // px
};

// `total` px less the gaps, cut for `wants`: half evenly, half by their shares, each at least what it needs.
inline std::vector<double> Cut(double total, std::span<const Want> wants, double gap)
{
    const size_t n = wants.size();
    std::vector<double> out(n, 0.0);
    if (n == 0)
        return out;
    const double room = std::max(double(n), total - gap * double(n - 1));
    double shares = 0, least = 0;
    for (const Want& w : wants)
        shares += std::max(w.share, 1e-6), least += w.least;
    if (least >= room) { // more than there is: each as much less as the others
        for (size_t i = 0; i < n; ++i)
            out[i] = least > 0 ? room * std::max(wants[i].least, 1.0) / std::max(least, 1.0) : room / double(n);
        const double sum = std::accumulate(out.begin(), out.end(), 0.0);
        for (double& v : out)
            v *= room / sum;
        return out;
    }
    std::vector<bool> held(n, false);
    for (;;) { // those that would get too little get what they need, the others share the rest
        double free = room, weight = 0;
        for (size_t i = 0; i < n; ++i)
            held[i] ? free -= wants[i].least : weight += 0.5 / double(n) + 0.5 * std::max(wants[i].share, 1e-6) / shares;
        bool again = false;
        for (size_t i = 0; i < n; ++i) {
            if (held[i]) {
                out[i] = wants[i].least;
                continue;
            }
            out[i] = free * (0.5 / double(n) + 0.5 * std::max(wants[i].share, 1e-6) / shares) / weight;
            if (out[i] + 0.01 < wants[i].least)
                held[i] = again = true;
        }
        if (!again)
            return out;
    }
}

struct Plan {
    std::vector<RECT> places;
    double cost = 1e30;
};

constexpr LONG kSlack = 8; // px a window may take more than its slot gives it

inline double LeastOf(const StageTile& t, bool across)
{
    const LONG least = across ? t.least.cx : t.least.cy, own = across ? t.own.cx : t.own.cy;
    return double(t.fixed ? std::max(least, own) : least);
}

// The windows from the left to the right, or from the top down.
inline std::vector<size_t> InOrder(std::span<const StageTile> tiles, bool columns)
{
    const auto along = [&](const StageTile& t) { return columns ? t.at.x : t.at.y; };
    std::vector<size_t> order(tiles.size());
    std::iota(order.begin(), order.end(), size_t(0));
    std::ranges::stable_sort(order, [&](size_t a, size_t b) { return along(tiles[a]) < along(tiles[b]); });
    return order;
}

// The windows in `order`: `groups` of them in each column, from the left (`columns`), or in each row, from the top.
inline Plan Lay(std::span<const StageTile> tiles, const RECT& area, double gap, std::vector<size_t> order, std::span<const size_t> groups, bool columns)
{
    const auto across = [&](const StageTile& t) { return columns ? t.at.y : t.at.x; };
    const double w = double(area.right - area.left), h = double(area.bottom - area.top);
    std::vector<Want> bands;
    size_t first = 0;
    for (const size_t count : groups) {
        const std::span<size_t> group(order.data() + first, count);
        std::ranges::stable_sort(group, [&](size_t a, size_t b) { return across(tiles[a]) < across(tiles[b]); });
        Want band{0, 0};
        for (const size_t i : group) {
            band.share = std::max(band.share, double(columns ? tiles[i].own.cx : tiles[i].own.cy));
            band.least = std::max(band.least, LeastOf(tiles[i], columns));
        }
        bands.push_back(band);
        first += count;
    }
    const std::vector<double> sizes = Cut(columns ? w : h, bands, gap);
    double owned = 0;
    for (const StageTile& t : tiles)
        owned += std::max(1.0, double(t.own.cx) * double(t.own.cy));
    Plan plan;
    plan.places.resize(tiles.size());
    plan.cost = 0;
    const double diagonal = std::max(1.0, std::hypot(w, h));
    double at = double(columns ? area.left : area.top);
    first = 0;
    for (size_t g = 0; g < groups.size(); ++g) {
        std::vector<Want> wants;
        for (size_t j = 0; j < groups[g]; ++j) {
            const StageTile& t = tiles[order[first + j]];
            wants.push_back({double(columns ? t.own.cy : t.own.cx), LeastOf(t, !columns)});
        }
        const std::vector<double> parts = Cut(columns ? h : w, wants, gap);
        double off = double(columns ? area.top : area.left);
        for (size_t j = 0; j < groups[g]; ++j) {
            const size_t i = order[first + j];
            const StageTile& t = tiles[i];
            const double x = columns ? at : off, y = columns ? off : at, tw = columns ? sizes[g] : parts[j], th = columns ? parts[j] : sizes[g];
            plan.places[i] = RECT{LONG(std::lround(x)), LONG(std::lround(y)), LONG(std::lround(x + tw)), LONG(std::lround(y + th))};
            off += parts[j] + gap;
            // Too small for the window: it would lie over the next one. Then its shape, too narrow or too flat to work
            // in, its size against the others', and the way there.
            plan.cost += 100 * (std::max(0.0, LeastOf(t, true) - tw) / std::max(1.0, w) + std::max(0.0, LeastOf(t, false) - th) / std::max(1.0, h));
            const double shape = tw / std::max(1.0, th), own = double(std::max<LONG>(1, t.own.cx)) / double(std::max<LONG>(1, t.own.cy));
            plan.cost += 0.6 * std::fabs(std::log(shape / own));
            plan.cost += 1.2 * (std::max(0.0, std::log(shape / 2.3)) + std::max(0.0, std::log(0.62 / shape)));
            const double part = tw * th / std::max(1.0, w * h), had = std::max(1.0, double(t.own.cx) * double(t.own.cy)) / owned;
            plan.cost += 0.35 * std::fabs(std::log(part / had));
            plan.cost += 0.5 * std::hypot(x + tw / 2 - double(t.at.x), y + th / 2 - double(t.at.y)) / diagonal;
        }
        at += sizes[g] + gap;
        first += groups[g];
    }
    return plan;
}

} // namespace stage_arrange

// A tile in its slot: all of it, but one that cannot be sized, or is small against its slot (a calculator), is in
// the middle of it, not blown up to fill it.
inline RECT StageFit(const StageTile& tile, const RECT& slot, const RECT& area)
{
    const LONG w = slot.right - slot.left, h = slot.bottom - slot.top;
    LONG tw = w, th = h;
    if (tile.fixed)
        tw = tile.own.cx, th = tile.own.cy;
    else if (tile.own.cx > 0 && tile.own.cy > 0 && tile.own.cx * 2 < w && tile.own.cy * 2 < h)
        tw = tile.own.cx * 3 / 2, th = tile.own.cy * 3 / 2;
    // No more than it takes, or it would stand in a corner of its place; no less, or it would stick out of the screen: too large
    // for its place it lies over the others.
    if (!tile.fixed)
        tw = std::max(tw, tile.least.cx), th = std::max(th, tile.least.cy), tw = tile.most.cx > 0 ? std::min(tw, tile.most.cx) : tw,
        th = tile.most.cy > 0 ? std::min(th, tile.most.cy) : th;
    if (tw == w && th == h)
        return slot;
    tw = std::clamp<LONG>(tw, 1, area.right - area.left), th = std::clamp<LONG>(th, 1, area.bottom - area.top);
    const LONG x = std::clamp<LONG>(slot.left + (w - tw) / 2, area.left, area.right - tw);
    const LONG y = std::clamp<LONG>(slot.top + (h - th) / 2, area.top, area.bottom - th);
    return RECT{x, y, x + tw, y + th};
}

// The slots are too small for what the windows take: they would lie over each other.
inline bool StageCrowded(std::span<const StageTile> tiles, std::span<const RECT> slots)
{
    for (size_t i = 0; i < tiles.size() && i < slots.size(); ++i)
        if (stage_arrange::LeastOf(tiles[i], true) > double(slots[i].right - slots[i].left + stage_arrange::kSlack) ||
            stage_arrange::LeastOf(tiles[i], false) > double(slots[i].bottom - slots[i].top + stage_arrange::kSlack))
            return true;
    return false;
}

// `area` cut into slots for `tiles`, `gap` px between them, in their order.
inline std::vector<RECT> StageSlots(std::span<const StageTile> tiles, const RECT& area, LONG gap)
{
    const size_t n = tiles.size();
    if (n == 0 || area.right <= area.left || area.bottom <= area.top)
        return {};
    stage_arrange::Plan best;
    const auto consider = [&](const std::vector<size_t>& order, std::span<const size_t> groups, bool columns) {
        stage_arrange::Plan plan = stage_arrange::Lay(tiles, area, double(gap), order, groups, columns);
        if (plan.cost < best.cost - 1e-9)
            best = std::move(plan);
    };
    for (const bool columns : {true, false}) {
        const std::vector<size_t> order = stage_arrange::InOrder(tiles, columns);
        if (n <= 6) { // every way to cut n into groups: a cut after window i or not
            for (unsigned cuts = 0; cuts < (1u << (n - 1)); ++cuts) {
                std::vector<size_t> groups{1};
                for (size_t i = 0; i + 1 < n; ++i)
                    (cuts >> i) & 1u ? groups.push_back(1) : void(++groups.back());
                consider(order, groups, columns);
            }
        } else { // many: even groups only
            for (size_t k = 1; k <= n; ++k) {
                std::vector<size_t> groups(k, n / k);
                for (size_t i = 0; i < n % k; ++i)
                    ++groups[i];
                consider(order, groups, columns);
            }
        }
    }
    if (n < 3 || n > 5 || !StageCrowded(tiles, best.places))
        return best.places;
    // They do not all fit from where they are: any of them with any other, then, as long as there is room for all. (Every
    // window's group as a digit of `code`; one that leaves a group out is another one's again.)
    size_t codes = 1;
    for (size_t i = 0; i < n; ++i)
        codes *= n;
    for (size_t code = 0; code < codes; ++code) {
        std::vector<std::vector<size_t>> sets(n);
        for (size_t i = 0, rest = code; i < n; ++i, rest /= n)
            sets[rest % n].push_back(i);
        std::vector<size_t> order, groups;
        bool gone = false, twice = false;
        for (const std::vector<size_t>& set : sets) {
            twice |= gone && !set.empty();
            gone |= set.empty();
            if (!set.empty())
                groups.push_back(set.size());
            order.insert(order.end(), set.begin(), set.end());
        }
        if (!twice)
            for (const bool columns : {true, false})
                consider(order, groups, columns);
    }
    return best.places;
}

inline std::vector<RECT> StageArrange(std::span<const StageTile> tiles, const RECT& area, LONG gap)
{
    std::vector<RECT> places = StageSlots(tiles, area, gap);
    for (size_t i = 0; i < places.size(); ++i)
        places[i] = StageFit(tiles[i], places[i], area);
    return places;
}

// The user sizes window `k`, its frame going from `from` to `to`: the slots with each border it moves moved for all
// that touch it, on both sides, as outer as each keeps its least size (`k` too: let go beyond that, it comes back).
inline std::vector<RECT> StageResize(std::span<const RECT> slots, size_t k, const RECT& from, const RECT& to, std::span<const SIZE> least, LONG gap)
{
    constexpr LONG kNear = 3, kLeast = 120;
    std::vector<RECT> out(slots.begin(), slots.end());
    const size_t n = slots.size();
    if (k >= n || least.size() != n)
        return out;
    struct Side {
        LONG RECT::*lo, RECT::*hi, RECT::*crossLo, RECT::*crossHi;
        bool wide;
    };
    constexpr Side kSides[] = {{&RECT::left, &RECT::right, &RECT::top, &RECT::bottom, true}, {&RECT::top, &RECT::bottom, &RECT::left, &RECT::right, false}};
    for (const Side& s : kSides)
        for (const bool outer : {true, false}) {
            const LONG RECT::* edge = outer ? s.hi : s.lo;
            const LONG was = slots[k].*edge;
            LONG by = to.*edge - from.*edge;
            if (std::abs(from.*edge - was) > kNear) // smaller than its slot: only once it is past the slot's border
                by = outer ? std::max<LONG>(0, to.*edge - was) : std::min<LONG>(0, to.*edge - was);
            if (by == 0)
                continue;
            // The border: `before` the windows that end at it, `after` those that start behind the gap. From one side
            // to the other and back, whoever touches moves with it.
            const LONG line = outer ? was : was - gap;
            std::vector<char> before(n, 0), after(n, 0);
            (outer ? before : after)[k] = 1;
            const auto touch = [&](size_t i, const std::vector<char>& others) {
                for (size_t j = 0; j < n; ++j)
                    if (others[j] && std::min(slots[i].*s.crossHi, slots[j].*s.crossHi) - std::max(slots[i].*s.crossLo, slots[j].*s.crossLo) > kNear)
                        return true;
                return false;
            };
            for (bool more = true; more;) {
                more = false;
                for (size_t i = 0; i < n; ++i) {
                    if (!before[i] && !after[i] && std::abs(slots[i].*s.hi - line) <= kNear && touch(i, after))
                        before[i] = 1, more = true;
                    if (!before[i] && !after[i] && std::abs(slots[i].*s.lo - line - gap) <= kNear && touch(i, before))
                        after[i] = 1, more = true;
                }
            }
            LONG down = -1000000, up = 1000000;
            for (size_t i = 0; i < n; ++i) {
                const LONG size = slots[i].*s.hi - slots[i].*s.lo;
                const LONG spare = std::max<LONG>(0, size - std::max(kLeast, s.wide ? least[i].cx : least[i].cy));
                if (before[i])
                    down = std::max(down, -spare);
                if (after[i])
                    up = std::min(up, spare);
            }
            by = std::clamp(by, down, up);
            for (size_t i = 0; i < n; ++i) {
                if (before[i])
                    out[i].*s.hi += by;
                if (after[i])
                    out[i].*s.lo += by;
            }
        }
    return out;
}

// Said to be maximized, does it fill what Windows gives it (`work`), or all of the screen? `slack` px: its border.
inline bool StageFillsWork(const RECT& frame, const RECT& work, const RECT& screen, LONG slack)
{
    const auto fills = [&](const RECT& r) {
        return std::abs(frame.left - r.left) <= slack && std::abs(frame.top - r.top) <= slack && std::abs(frame.right - r.right) <= slack &&
               std::abs(frame.bottom - r.bottom) <= slack;
    };
    return fills(work) || fills(screen);
}

// One of them has gone: those whose edges make up a whole side of the room it leaves grow into it, above it or below it first
// (its column), then beside it; the others stay just as they are. `slots`: of those that remain. Nothing if the room left is no
// one rectangle, if no side of it can grow, or if that made a window flat and wide: then all are laid out anew.
inline std::optional<std::vector<RECT>> StageCloseUp(std::span<const RECT> slots, const RECT& area, std::span<const char> fixed, LONG gap)
{
    constexpr LONG kNear = 4, kFlat = 3;
    const size_t n = slots.size();
    if (n < 2 || fixed.size() != n)
        return std::nullopt;
    const auto wide = [&](const RECT& r) { return RECT{2 * r.left - gap, 2 * r.top - gap, 2 * r.right + gap, 2 * r.bottom + gap}; }; // the gaps shared out
    const auto lines = [&](LONG RECT::* lo, LONG RECT::* hi) {
        std::vector<LONG> all{wide(area).*lo, wide(area).*hi};
        for (const RECT& s : slots)
            all.push_back(wide(s).*lo), all.push_back(wide(s).*hi);
        std::ranges::sort(all);
        return all;
    };
    const std::vector<LONG> xs = lines(&RECT::left, &RECT::right), ys = lines(&RECT::top, &RECT::bottom);
    RECT room{};
    long long left = 0;
    for (size_t x = 0; x + 1 < xs.size(); ++x)
        for (size_t y = 0; y + 1 < ys.size(); ++y) {
            const RECT cell{xs[x], ys[y], xs[x + 1], ys[y + 1]};
            if (cell.right - cell.left <= 2 * kNear || cell.bottom - cell.top <= 2 * kNear)
                continue;
            const POINT at{cell.left + kNear, cell.top + kNear};
            const RECT whole = wide(area);
            if (!PtInRect(&whole, at) || std::ranges::any_of(slots, [&](const RECT& s) {
                    const RECT r = wide(s);
                    return PtInRect(&r, at) != FALSE;
                }))
                continue;
            left += 1LL * (cell.right - cell.left) * (cell.bottom - cell.top);
            if (IsRectEmpty(&room))
                room = cell;
            else
                room = RECT{std::min(room.left, cell.left), std::min(room.top, cell.top), std::max(room.right, cell.right), std::max(room.bottom, cell.bottom)};
        }
    const long long full = 1LL * (room.right - room.left) * (room.bottom - room.top);
    if (left == 0 || full - left > full / 20)
        return std::nullopt;
    room = RECT{(room.left + gap) / 2, (room.top + gap) / 2, (room.right - gap) / 2, (room.bottom - gap) / 2};
    struct Side {
        LONG RECT::*mine, RECT::*theirs, RECT::*end, RECT::*lo, RECT::*hi;
        LONG sign;
    };
    constexpr Side kSides[] = {{&RECT::top, &RECT::bottom, &RECT::bottom, &RECT::left, &RECT::right, -1},   // those above it
                               {&RECT::bottom, &RECT::top, &RECT::top, &RECT::left, &RECT::right, 1},       // below
                               {&RECT::left, &RECT::right, &RECT::right, &RECT::top, &RECT::bottom, -1},    // at its left
                               {&RECT::right, &RECT::left, &RECT::left, &RECT::top, &RECT::bottom, 1}};     // at its right
    for (const Side& side : kSides) {
        std::vector<RECT> out(slots.begin(), slots.end());
        LONG covered = 0;
        size_t many = 0;
        bool good = true;
        for (size_t i = 0; i < n && good; ++i) {
            const LONG from = std::max(slots[i].*side.lo, room.*side.lo), to = std::min(slots[i].*side.hi, room.*side.hi);
            if (to - from <= kNear || std::abs(slots[i].*side.theirs - (room.*side.mine + side.sign * gap)) > kNear)
                continue; // not at this side
            good = !fixed[i] && slots[i].*side.lo >= room.*side.lo - kNear && slots[i].*side.hi <= room.*side.hi + kNear;
            covered += to - from;
            ++many;
            out[i].*side.theirs = room.*side.end;
            good = good && (side.lo == &RECT::left || (out[i].right - out[i].left) < kFlat * (out[i].bottom - out[i].top));
        }
        if (good && many > 0 && covered + LONG(many - 1) * gap >= room.*side.hi - room.*side.lo - LONG(2 * many) * kNear)
            return out;
    }
    return std::nullopt;
}

// Room a window left as the user made it smaller, at its side: the neighbour whose whole edge faces it grows into it. `k`
// keeps the size the user gave it, but for its border falling in line with the others' when it was let go near them.
inline std::vector<RECT> StageFill(std::span<const RECT> slots, size_t k, const RECT& area, std::span<const char> fixed, LONG gap)
{
    constexpr LONG kNear = 3, kLeast = 24; // less is not worth a move
    std::vector<RECT> out(slots.begin(), slots.end());
    const size_t n = slots.size();
    if (k >= n || fixed.size() != n)
        return out;
    const LONG snap = 2 * gap;
    const auto line = [&](LONG RECT::* lo, LONG RECT::* hi) {
        for (const bool outer : {true, false}) {
            const LONG is = outer ? slots[k].*hi : slots[k].*lo;
            LONG best = (outer ? area.*hi : area.*lo) - is;
            for (size_t j = 0; j < n; ++j)
                if (j != k)
                    for (const LONG at : outer ? std::array<LONG, 2>{slots[j].*hi, slots[j].*lo - gap} : std::array<LONG, 2>{slots[j].*lo, slots[j].*hi + gap})
                        if (std::abs(at - is) < std::abs(best))
                            best = at - is;
            if (std::abs(best) <= snap && slots[k].*hi - slots[k].*lo > 4 * snap)
                (outer ? out[k].*hi : out[k].*lo) += best;
        }
    };
    line(&RECT::left, &RECT::right);
    line(&RECT::top, &RECT::bottom);
    for (size_t j = 0; j < n; ++j) // the line it fell in with must not lie in another one
        if (RECT both{}; j != k && IntersectRect(&both, &out[k], &out[j]))
            out[k] = slots[k];
    // Up and down first: a window reads better taller than wider.
    struct Way {
        LONG RECT::*lo, RECT::*hi, RECT::*crossLo, RECT::*crossHi;
    };
    constexpr Way kWays[] = {{&RECT::top, &RECT::bottom, &RECT::left, &RECT::right}, {&RECT::left, &RECT::right, &RECT::top, &RECT::bottom}};
    for (const Way& w : kWays)
        for (size_t i = 0; i < n; ++i) {
            if (i == k || fixed[i])
                continue;
            for (const bool outer : {true, false}) {
                LONG to = outer ? area.*w.hi : area.*w.lo;
                for (size_t j = 0; j < n; ++j) {
                    if (j == i || std::min(out[i].*w.crossHi, out[j].*w.crossHi) - std::max(out[i].*w.crossLo, out[j].*w.crossLo) <= -gap + kNear)
                        continue; // not in its way, with the gap between them
                    if (outer && out[j].*w.lo >= out[i].*w.hi - kNear)
                        to = std::min(to, out[j].*w.lo - gap);
                    else if (!outer && out[j].*w.hi <= out[i].*w.lo + kNear)
                        to = std::max(to, out[j].*w.hi + gap);
                }
                if (outer ? to - out[i].*w.hi >= kLeast : out[i].*w.lo - to >= kLeast)
                    (outer ? out[i].*w.hi : out[i].*w.lo) = to;
            }
        }
    return out;
}

// The area the windows are laid out in is another one (the taskbar went, or came back): a slot of the old one in the new
// one, the gaps as wide as they were.
inline RECT StageSlotIn(const RECT& slot, const RECT& was, const RECT& is, LONG gap)
{
    const auto along = [gap](LONG lo, LONG hi, LONG a0, LONG a1, LONG b0, LONG b1, LONG& outLo, LONG& outHi) {
        const double k = double(b1 - b0 + gap) / std::max(1.0, double(a1 - a0 + gap));
        outLo = b0 + LONG(std::lround(double(lo - a0) * k));
        outHi = b0 + LONG(std::lround(double(hi + gap - a0) * k)) - gap;
    };
    RECT out{};
    along(slot.left, slot.right, was.left, was.right, is.left, is.right, out.left, out.right);
    along(slot.top, slot.bottom, was.top, was.bottom, is.top, is.bottom, out.top, out.bottom);
    return out;
}

// A window that stands by itself: from edge to edge it stays so, at one edge it goes along with it, and one in the open
// stays where it is, unless the bar would come to lie over it.
inline RECT StageFrameIn(const RECT& frame, const RECT& was, const RECT& is, LONG reach, bool fixed)
{
    const auto along = [&](LONG lo, LONG hi, LONG a0, LONG a1, LONG b0, LONG b1, LONG& outLo, LONG& outHi) {
        const bool first = lo <= a0 + reach, last = hi >= a1 - reach;
        outLo = lo, outHi = hi;
        if (first && last && !fixed) {
            outLo = b0, outHi = b1;
            return;
        }
        if (first != last)
            outLo += first ? b0 - lo : b1 - hi, outHi += first ? b0 - lo : b1 - hi;
        if (outHi > b1)
            outLo -= outHi - b1, outHi = b1;
        if (outLo < b0) {
            outHi = fixed ? outHi + b0 - outLo : std::min(b1, outHi + b0 - outLo);
            outLo = b0;
        }
    };
    RECT out{};
    along(frame.left, frame.right, was.left, was.right, is.left, is.right, out.left, out.right);
    along(frame.top, frame.bottom, was.top, was.bottom, is.top, is.bottom, out.top, out.bottom);
    return out;
}

// A window asked to be at `to` is `is`, larger than that: with the size it has, as near to it as it can be without reaching over
// the edge of `area`. As it is, if it is no larger, or there is no area.
inline RECT StageShift(const RECT& is, const RECT& to, const RECT& area)
{
    const LONG w = is.right - is.left, h = is.bottom - is.top;
    if (IsRectEmpty(&area) || (w <= to.right - to.left + 2 && h <= to.bottom - to.top + 2))
        return is;
    const auto along = [](LONG lo, LONG size, LONG a0, LONG a1) { return std::max(a0, std::min(lo, a1 - size)); };
    const LONG x = along(to.left, w, area.left, area.right), y = along(to.top, h, area.top, area.bottom);
    return RECT{x, y, x + w, y + h};
}

// Windows lying over each other by more than a sliver: a set to lay out anew when it comes to the stage.
inline bool StageOverlap(std::span<const RECT> frames)
{
    for (size_t i = 0; i < frames.size(); ++i)
        for (size_t j = i + 1; j < frames.size(); ++j) {
            RECT both{};
            if (!IntersectRect(&both, &frames[i], &frames[j]))
                continue;
            const auto size = [](const RECT& r) { return double(r.right - r.left) * double(r.bottom - r.top); };
            if (size(both) > 0.04 * std::min(size(frames[i]), size(frames[j])))
                return true;
        }
    return false;
}

// On its way, `e` of it done. Its size goes on its own: each edge rounded by itself, it would be a pixel smaller now and then.
// But an edge that stays where it is stays there to the pixel.
inline RECT StageRectAt(const RECT& a, const RECT& b, float e)
{
    const auto at = [e](LONG from, LONG to) { return from + LONG(std::lround(float(to - from) * e)); };
    const LONG left = at(a.left, b.left), top = at(a.top, b.top);
    return RECT{left, top, a.right == b.right ? b.right : left + at(a.right - a.left, b.right - b.left),
                a.bottom == b.bottom ? b.bottom : top + at(a.bottom - a.top, b.bottom - b.top)};
}

// A window of its own size `own` in the middle of `area`, as far as there is room for it (least, most: 0: any). One that reaches
// from the top to the bottom without filling it is a part of a set, or of the screen, that was left over: an ordinary window then.
inline RECT StageMiddle(SIZE own, const RECT& area, SIZE least, SIZE most, bool sizable)
{
    const LONG wide = area.right - area.left, tall = area.bottom - area.top;
    if (sizable) {
        if (own.cy >= tall * 19 / 20 && own.cx < wide * 9 / 10) {
            own = SIZE{std::max(least.cx, wide * 5 / 8), std::max(least.cy, tall * 4 / 5)};
            own = SIZE{most.cx > 0 ? std::min(own.cx, most.cx) : own.cx, most.cy > 0 ? std::min(own.cy, most.cy) : own.cy};
        }
        own = SIZE{std::min(own.cx, wide), std::min(own.cy, tall)};
    }
    // Larger than the area: from its corner, so that its title bar can be reached.
    const POINT at{area.left + std::max<LONG>(0, (wide - own.cx) / 2), area.top + std::max<LONG>(0, (tall - own.cy) / 2)};
    return RECT{at.x, at.y, at.x + own.cx, at.y + own.cy};
}

// A frame held by an edge or a corner (x: -1 left, 1 right; y: -1 top, 1 bottom), the mouse `by` further: no smaller than `least`.
inline RECT StageDragEdge(const RECT& frame, POINT by, int x, int y, SIZE least)
{
    RECT to = frame;
    const LONG w = std::min(std::max<LONG>(least.cx, 1), frame.right - frame.left), h = std::min(std::max<LONG>(least.cy, 1), frame.bottom - frame.top);
    if (x < 0)
        to.left = std::min(frame.left + by.x, frame.right - w);
    else if (x > 0)
        to.right = std::max(frame.right + by.x, frame.left + w);
    if (y < 0)
        to.top = std::min(frame.top + by.y, frame.bottom - h);
    else if (y > 0)
        to.bottom = std::max(frame.bottom + by.y, frame.top + h);
    return to;
}

inline bool StageNearRect(const RECT& a, const RECT& b, LONG by)
{
    return std::abs(a.left - b.left) <= by && std::abs(a.top - b.top) <= by && std::abs(a.right - b.right) <= by && std::abs(a.bottom - b.bottom) <= by;
}

} // namespace wuyou
