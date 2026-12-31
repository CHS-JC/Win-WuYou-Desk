// Where the windows behind an icon of Work&Flow's strip lie once it is clicked (ui/stage_fan.h): side by side at one height,
// each with its title below; in further rows only where they would get too small to be told apart.
#pragma once

#include <d2d1.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace wuyou {

struct StageFanCard {
    D2D1_RECT_F rect{};    // all of it, content DIP
    D2D1_RECT_F picture{}; // the window's picture, its own proportions
    D2D1_RECT_F title{};   // two lines
    size_t row = 0;
};

struct StageFanLayout {
    std::vector<StageFanCard> cards;
    D2D1_SIZE_F size{};
};

inline constexpr float kStageFanPad = 10, kStageFanGap = 8, kStageFanCardPad = 10, kStageFanTitleH = 36, kStageFanTitleGap = 8;
inline constexpr float kStageFanMostW = 214, kStageFanMostH = 138, kStageFanLeastH = 84, kStageFanLeastW = 128;

// `sizes`: the pictures' (only their proportions count). towardsRight: the first lies at the right, beside a strip there.
inline StageFanLayout LayStageFan(const std::vector<D2D1_SIZE_F>& sizes, float maxWidth, bool towardsRight = false)
{
    StageFanLayout out;
    const size_t n = sizes.size();
    if (n == 0)
        return out;
    const auto fit = [&](size_t i, float h) {
        const float w = std::max(sizes[i].width, 1.f), t = std::max(sizes[i].height, 1.f);
        const float k = std::min(h / t, kStageFanMostW * h / kStageFanMostH / w);
        return D2D1::SizeF(w * k, t * k);
    };
    const auto cardW = [&](size_t i, float h) { return std::max(fit(i, h).width, kStageFanLeastW) + 2 * kStageFanCardPad; };
    const auto rowW = [&](size_t from, size_t to, float h) {
        float w = 2 * kStageFanPad + kStageFanGap * float(to - from - 1);
        for (size_t i = from; i < to; ++i)
            w += cardW(i, h);
        return w;
    };
    size_t per = n; // in a row
    float h = kStageFanMostH;
    for (size_t rows = 1; rows <= n; ++rows) {
        per = (n + rows - 1) / rows;
        const auto fits = [&] {
            for (size_t from = 0; from < n; from += per)
                if (rowW(from, std::min(n, from + per), h) > maxWidth)
                    return false;
            return true;
        };
        for (h = kStageFanMostH; h > kStageFanLeastH && !fits();)
            h = std::max(kStageFanLeastH, h - 4);
        if (fits())
            break;
    }
    const float cardH = 2 * kStageFanCardPad + h + kStageFanTitleGap + kStageFanTitleH;
    for (size_t from = 0; from < n; from += per)
        out.size.width = std::max(out.size.width, rowW(from, std::min(n, from + per), h));
    const size_t rows = (n + per - 1) / per;
    out.size.height = 2 * kStageFanPad + cardH * float(rows) + kStageFanGap * float(rows - 1);
    for (size_t i = 0; i < n; ++i) {
        StageFanCard card;
        card.row = i / per;
        const float x = i % per == 0 ? kStageFanPad : out.cards.back().rect.right + kStageFanGap;
        const float y = kStageFanPad + (cardH + kStageFanGap) * float(card.row);
        card.rect = D2D1::RectF(x, y, x + cardW(i, h), y + cardH);
        const D2D1_SIZE_F p = fit(i, h);
        const float cx = (card.rect.left + card.rect.right) / 2, bottom = y + kStageFanCardPad + h;
        card.picture = D2D1::RectF(cx - p.width / 2, bottom - p.height, cx + p.width / 2, bottom);
        card.title = D2D1::RectF(card.rect.left + kStageFanCardPad, bottom + kStageFanTitleGap, card.rect.right - kStageFanCardPad,
                                 bottom + kStageFanTitleGap + kStageFanTitleH);
        out.cards.push_back(card);
    }
    if (towardsRight)
        for (StageFanCard& card : out.cards)
            for (D2D1_RECT_F* r : {&card.rect, &card.picture, &card.title}) {
                const float left = out.size.width - r->right;
                r->right = out.size.width - r->left, r->left = left;
            }
    return out;
}

// The one the arrow keys go to from `at` (-1: none yet), `step` places on; it stops at the ends.
inline int StepStageFan(int at, int step, int count)
{
    if (count <= 0)
        return -1;
    return at < 0 ? 0 : std::clamp(at + step, 0, count - 1);
}

} // namespace wuyou
