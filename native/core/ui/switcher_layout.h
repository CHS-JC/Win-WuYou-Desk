// Where Alt+Tab's cards go (ui/window_switcher.h): rows of cards, and moving the choice from row to row.
#pragma once

#include <d2d1.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace atrium {

// Each card's size (DIP) given: the rows they fall into within `maxWidth` (in their order), every row
// centred in the widest; the whole's size in `size`.
inline std::vector<D2D1_RECT_F> FlowCards(const std::vector<D2D1_SIZE_F>& cards, float maxWidth, float gap, D2D1_SIZE_F& size)
{
    struct Row {
        size_t from, to;
        float width, height, y;
    };
    std::vector<Row> rows;
    size = D2D1::SizeF(0, 0);
    float y = 0;
    for (size_t i = 0; i < cards.size();) {
        size_t end = i;
        float w = 0, h = 0;
        while (end < cards.size()) {
            const float next = w + (end > i ? gap : 0) + cards[end].width;
            if (end > i && next > maxWidth)
                break;
            w = next;
            h = std::max(h, cards[end].height);
            ++end;
        }
        rows.push_back({i, end, w, h, y});
        size.width = std::max(size.width, w);
        y += h + gap;
        i = end;
    }
    size.height = rows.empty() ? 0 : y - gap;
    std::vector<D2D1_RECT_F> out(cards.size());
    for (const Row& row : rows) {
        float x = (size.width - row.width) / 2;
        for (size_t k = row.from; k < row.to; ++k) {
            const float top = row.y + (row.height - cards[k].height) / 2;
            out[k] = D2D1::RectF(x, top, x + cards[k].width, top + cards[k].height);
            x += cards[k].width + gap;
        }
    }
    return out;
}

// The card above or below card `from` (`rows` -1 or 1) nearest it across; `from` itself at the top or bottom.
inline size_t CardAcross(const std::vector<D2D1_RECT_F>& cards, size_t from, int rows)
{
    if (from >= cards.size() || rows == 0)
        return from;
    const D2D1_RECT_F& a = cards[from];
    const float ax = (a.left + a.right) / 2, ay = (a.top + a.bottom) / 2;
    size_t best = from;
    float bestDy = 1e9f, bestDx = 1e9f;
    for (size_t i = 0; i < cards.size(); ++i) {
        const float dy = ((cards[i].top + cards[i].bottom) / 2 - ay) * float(rows > 0 ? 1 : -1);
        if (dy <= 1)
            continue;
        const float dx = std::fabs((cards[i].left + cards[i].right) / 2 - ax);
        if (dy < bestDy - 1 || (std::fabs(dy - bestDy) <= 1 && dx < bestDx)) {
            best = i;
            bestDy = dy;
            bestDx = dx;
        }
    }
    return best;
}

} // namespace atrium
