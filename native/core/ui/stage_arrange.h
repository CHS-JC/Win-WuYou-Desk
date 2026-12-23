// Where the windows of a set lie on the stage: beside each other, none over another. The stage is cut into
// columns of windows one above the other (or rows of windows beside each other); of all such cuts the one that
// suits the windows best is taken: their shapes, how large they are against each other, the least size each
// accepts, and where they are already, so that nothing crosses the screen without need.
#pragma once

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <span>
#include <vector>

namespace wuyou {

struct StageTile {
    SIZE own{};         // its own size, px
    SIZE least{};       // the smallest it is known to accept (0: not known)
    bool fixed = false; // it cannot be sized: it keeps its size, in the middle of its place
    POINT at{};         // where its middle is, or is wanted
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

inline double LeastOf(const StageTile& t, bool across)
{
    const LONG least = across ? t.least.cx : t.least.cy, own = across ? t.own.cx : t.own.cy;
    return double(t.fixed ? std::max(least, own) : least);
}

// `groups` windows in each column, from the left (`columns`), or in each row, from the top.
inline Plan Lay(std::span<const StageTile> tiles, const RECT& area, double gap, std::span<const size_t> groups, bool columns)
{
    const auto along = [&](const StageTile& t) { return columns ? t.at.x : t.at.y; };
    const auto across = [&](const StageTile& t) { return columns ? t.at.y : t.at.x; };
    std::vector<size_t> order(tiles.size());
    std::iota(order.begin(), order.end(), size_t(0));
    std::ranges::stable_sort(order, [&](size_t a, size_t b) { return along(tiles[a]) < along(tiles[b]); });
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

// Places for `tiles` in `area`, `gap` px between them, in their order.
inline std::vector<RECT> StageArrange(std::span<const StageTile> tiles, const RECT& area, LONG gap)
{
    const size_t n = tiles.size();
    if (n == 0 || area.right <= area.left || area.bottom <= area.top)
        return {};
    stage_arrange::Plan best;
    const auto consider = [&](std::span<const size_t> groups) {
        for (const bool columns : {true, false}) {
            stage_arrange::Plan plan = stage_arrange::Lay(tiles, area, double(gap), groups, columns);
            if (plan.cost < best.cost - 1e-9)
                best = std::move(plan);
        }
    };
    if (n <= 6) { // every way to cut n into groups: a cut after window i or not
        for (unsigned cuts = 0; cuts < (1u << (n - 1)); ++cuts) {
            std::vector<size_t> groups{1};
            for (size_t i = 0; i + 1 < n; ++i)
                (cuts >> i) & 1u ? groups.push_back(1) : void(++groups.back());
            consider(groups);
        }
    } else { // many: even groups only
        for (size_t k = 1; k <= n; ++k) {
            std::vector<size_t> groups(k, n / k);
            for (size_t i = 0; i < n % k; ++i)
                ++groups[i];
            consider(groups);
        }
    }
    for (size_t i = 0; i < n; ++i) {
        // One that cannot be sized, or is small against its place (a calculator): in the middle of it, not
        // blown up to fill it.
        RECT& r = best.places[i];
        const LONG w = r.right - r.left, h = r.bottom - r.top;
        LONG tw = w, th = h;
        const SIZE own = tiles[i].own;
        if (tiles[i].fixed)
            tw = own.cx, th = own.cy;
        else if (own.cx > 0 && own.cy > 0 && own.cx * 2 < w && own.cy * 2 < h)
            tw = own.cx * 3 / 2, th = own.cy * 3 / 2;
        tw = std::clamp<LONG>(tw, 1, area.right - area.left), th = std::clamp<LONG>(th, 1, area.bottom - area.top);
        const LONG x = std::clamp<LONG>(r.left + (w - tw) / 2, area.left, area.right - tw),
                   y = std::clamp<LONG>(r.top + (h - th) / 2, area.top, area.bottom - th);
        r = RECT{x, y, x + tw, y + th};
    }
    return best.places;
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

inline bool StageNearRect(const RECT& a, const RECT& b, LONG by)
{
    return std::abs(a.left - b.left) <= by && std::abs(a.top - b.top) <= by && std::abs(a.right - b.right) <= by && std::abs(a.bottom - b.bottom) <= by;
}

} // namespace wuyou
