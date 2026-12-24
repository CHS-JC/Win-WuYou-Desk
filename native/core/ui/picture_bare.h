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

// bgra: `stride` bytes a row. Bare parts at the right and below take on the tone beside them: one for each, as the colours
// themselves drawn out were stripes. True: there were some.
inline bool FillBareEdges(uint8_t* bgra, int width, int height, size_t stride)
{
    const auto at = [&](int x, int y) { return bgra + size_t(y) * stride + size_t(x) * 4; };
    const auto fill = [&](int left, int top, int fromX, int fromY, int stepX, int stepY, int count) {
        size_t sum[3]{};
        for (int i = 0; i < count; ++i)
            for (size_t c = 0; c < 3; ++c)
                sum[c] += at(fromX + i * stepX, fromY + i * stepY)[c];
        for (int y = top; y < height; ++y)
            for (int x = left; x < width; ++x) {
                uint8_t* p = at(x, y);
                for (size_t c = 0; c < 3; ++c)
                    p[c] = uint8_t(sum[c] / size_t(count));
                p[3] = 255;
            }
    };
    const int right = BareEdge(width, height, [&](int d, int a) { return at(width - 1 - d, a); });
    const int below = BareEdge(height, width, [&](int d, int a) { return at(a, height - 1 - d); });
    if (right > 0)
        fill(width - right - 1, 0, width - right - 3, 0, 0, 1, height - below);
    if (below > 0)
        fill(0, height - below - 1, 0, height - below - 3, 1, 0, width - right - 1);
    return right > 0 || below > 0;
}

} // namespace wuyou
