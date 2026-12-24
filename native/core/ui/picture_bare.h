// The part of a window's picture it has not drawn yet: just made larger, an app that draws itself with the graphics card
// (Chromium, Electron) is plain black along its right or lower edge until its next frame. Taken just then, that picture
// flew with a black bar on it.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace wuyou {

inline constexpr int kBareLeast = 6; // px: narrower than that it may be a border

// How many px along one side are bare: black from end to end, title bar included, with something else right beside them.
// `at(depth, along)`: the px `depth` from that side.
template<class At> int BareEdge(int depth, int along, const At& at)
{
    constexpr int kStep = 7, kRim = 2; // (a border of a px or two can lie round it)
    if (depth < 8 * kBareLeast || along < 64)
        return 0;
    const auto black = [&](int d, int a) {
        const uint8_t* p = at(d, a);
        return p[0] <= 2 && p[1] <= 2 && p[2] <= 2;
    };
    int bare = kRim;
    for (; bare < depth * 3 / 4; ++bare) {
        bool all = true;
        for (int a = kStep; a < along - kStep && all; a += kStep)
            all = black(bare, a);
        if (!all)
            break;
    }
    if (bare < kBareLeast || bare >= depth * 3 / 4)
        return 0;
    // An app that is black itself, or a film with bars beside it, has more black next to them.
    int seen = 0, other = 0;
    for (int a = kStep; a < along - kStep; a += kStep)
        ++seen, other += !black(std::min(bare + 2, depth - 1), a);
    return other * 5 >= seen * 3 ? bare : 0; // (not all: it can be bare on both sides)
}

// bgra: `stride` bytes a row. Bare parts at the right and below take on the colours beside them. True: there were some.
inline bool FillBareEdges(uint8_t* bgra, int width, int height, size_t stride)
{
    const auto at = [&](int x, int y) { return bgra + size_t(y) * stride + size_t(x) * 4; };
    const auto copy = [](uint8_t* to, const uint8_t* from) { std::copy_n(from, 4, to); };
    const int right = BareEdge(width, height, [&](int d, int a) { return at(width - 1 - d, a); });
    if (right > 0)
        for (int y = 0; y < height; ++y)
            for (int x = width - right - 1; x < width; ++x)
                copy(at(x, y), at(width - right - 3, y));
    const int below = BareEdge(height, width, [&](int d, int a) { return at(a, height - 1 - d); });
    if (below > 0)
        for (int y = height - below - 1; y < height; ++y)
            std::copy_n(at(0, height - below - 3), size_t(width) * 4, at(0, y));
    return right > 0 || below > 0;
}

} // namespace wuyou
