// Where Win+Tab's overview (ui/window_overview.h) puts the windows, and moving the choice among them.
#pragma once

#include <d2d1.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace atrium {

// The windows' sizes given (DIP, as they are on the screen): each one's place in `area`, all of them as large
// as they fit (at most `maxScale` of their size, one scale for all, so that their sizes keep telling them
// apart), in rows in their order, each row centred, the rows centred. `gapX` between two in a row, `gapY`
// between rows (room for each one's title under it).
inline std::vector<D2D1_RECT_F> SpreadWindows(const std::vector<D2D1_SIZE_F>& sizes, D2D1_RECT_F area, float gapX, float gapY, float maxScale)
{
    const size_t n = sizes.size();
    std::vector<D2D1_RECT_F> out(n, D2D1::RectF(area.left, area.top, area.left, area.top));
    const float aw = area.right - area.left, ah = area.bottom - area.top;
    if (n == 0 || aw <= 0 || ah <= 0)
        return out;
    auto w = [&](size_t i) { return std::max(sizes[i].width, 1.f); };
    auto h = [&](size_t i) { return std::max(sizes[i].height, 1.f); };
    float total = 0;
    for (size_t i = 0; i < n; ++i)
        total += w(i);
    float bestScale = -1;
    std::vector<size_t> best; // where each row starts
    for (size_t rows = 1; rows <= n; ++rows) {
        // Rows of about equal width: a window starts the next row once the ones before it fill this one.
        std::vector<size_t> starts{0};
        const float target = total / float(rows);
        float acc = 0;
        for (size_t i = 0; i < n; ++i) {
            if (i > starts.back() && starts.size() < rows && acc + w(i) / 2 > target * float(starts.size()))
                starts.push_back(i);
            acc += w(i);
        }
        float scale = maxScale, height = 0;
        for (size_t r = 0; r < starts.size(); ++r) {
            const size_t from = starts[r], to = r + 1 < starts.size() ? starts[r + 1] : n;
            float rowW = 0, rowH = 0;
            for (size_t i = from; i < to; ++i) {
                rowW += w(i);
                rowH = std::max(rowH, h(i));
            }
            scale = std::min(scale, (aw - gapX * float(to - from - 1)) / rowW);
            height += rowH;
        }
        scale = std::min(scale, (ah - gapY * float(starts.size() - 1)) / height);
        if (scale > bestScale + 1e-4f) {
            bestScale = scale;
            best = std::move(starts);
        }
    }
    if (bestScale <= 0)
        return out;
    float height = 0;
    std::vector<float> rowH(best.size(), 0.f);
    for (size_t r = 0; r < best.size(); ++r) {
        const size_t to = r + 1 < best.size() ? best[r + 1] : n;
        for (size_t i = best[r]; i < to; ++i)
            rowH[r] = std::max(rowH[r], h(i) * bestScale);
        height += rowH[r];
    }
    height += gapY * float(best.size() - 1);
    float y = area.top + (ah - height) / 2;
    for (size_t r = 0; r < best.size(); ++r) {
        const size_t from = best[r], to = r + 1 < best.size() ? best[r + 1] : n;
        float rowW = gapX * float(to - from - 1);
        for (size_t i = from; i < to; ++i)
            rowW += w(i) * bestScale;
        float x = area.left + (aw - rowW) / 2;
        for (size_t i = from; i < to; ++i) {
            const float iw = w(i) * bestScale, ih = h(i) * bestScale, top = y + (rowH[r] - ih) / 2;
            out[i] = D2D1::RectF(x, top, x + iw, top + ih);
            x += iw + gapX;
        }
        y += rowH[r] + gapY;
    }
    return out;
}

// The window the arrow keys go to from `from`, (dx, dy) the arrow (one of them ±1): the nearest one whose centre
// lies that way, distance across counting double. `from` itself when there is none.
inline size_t SpreadToward(const std::vector<D2D1_RECT_F>& places, size_t from, int dx, int dy)
{
    if (from >= places.size() || (dx == 0 && dy == 0))
        return from;
    auto cx = [&](size_t i) { return (places[i].left + places[i].right) / 2; };
    auto cy = [&](size_t i) { return (places[i].top + places[i].bottom) / 2; };
    size_t best = from;
    float bestScore = 1e30f;
    for (size_t i = 0; i < places.size(); ++i) {
        if (i == from)
            continue;
        const float ex = cx(i) - cx(from), ey = cy(i) - cy(from);
        const float along = dx != 0 ? ex * float(dx) : ey * float(dy), across = dx != 0 ? std::fabs(ey) : std::fabs(ex);
        if (along <= 1)
            continue;
        const float score = along + 2 * across;
        if (score < bestScore) {
            bestScore = score;
            best = i;
        }
    }
    return best;
}

} // namespace atrium
