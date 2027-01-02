// Where everything in WorkDesk's panel lies (ui/work_desk_panel.h): a head with its buttons, the phone's card below it
// while there is one, and what was put here in rows of three, scrolling when there are more than fit. DIP, pure.
#pragma once

#include <d2d1.h>

#include <algorithm>
#include <cstddef>

namespace wuyou {

constexpr float kDeskW = 396, kDeskPad = 14, kDeskHead = 50, kDeskButton = 32;
constexpr float kDeskGap = 10, kDeskThumb = 84, kDeskName = 24, kDeskRow = kDeskThumb + kDeskName + 8;
constexpr float kDeskEmpty = 132, kDeskFoot = 40, kDeskQr = 176, kDeskPhoneRow = 48;
constexpr int kDeskColumns = 3, kDeskRows = 4; // rows seen at most
constexpr float kDeskTile = (kDeskW - 2 * kDeskPad - (kDeskColumns - 1) * kDeskGap) / kDeskColumns;

enum class DeskPhone { Off, Starting, Waiting, Connected, Cable, Failed }; // Cable: it needs nothing but to be told of

struct DeskLayout {
    float height = 0;
    D2D1_RECT_F phone{}; // empty: none
    D2D1_RECT_F list{};  // what shows of the rows
    D2D1_RECT_F foot{};  // "deleted, undo"; empty: none
    float content = 0;   // the rows' height

    // The i-th one, before scrolling.
    D2D1_RECT_F Tile(size_t i) const
    {
        const float x = kDeskPad + float(i % kDeskColumns) * (kDeskTile + kDeskGap), y = list.top + float(i / kDeskColumns) * kDeskRow;
        return D2D1::RectF(x, y, x + kDeskTile, y + kDeskThumb + kDeskName);
    }
};

inline float DeskPhoneHeight(DeskPhone phone)
{
    switch (phone) {
    case DeskPhone::Off: return 0;
    case DeskPhone::Waiting: return kDeskQr + 2 * kDeskPad;
    default: return kDeskPhoneRow;
    }
}

// room: how high the panel may be.
inline DeskLayout LayDesk(size_t count, DeskPhone phone, bool undo, float room)
{
    DeskLayout l;
    float y = kDeskHead;
    if (const float h = DeskPhoneHeight(phone); h > 0) {
        l.phone = D2D1::RectF(kDeskPad, y, kDeskW - kDeskPad, y + h);
        y += h + kDeskPad;
    }
    const size_t rows = (count + kDeskColumns - 1) / kDeskColumns;
    l.content = count ? float(rows) * kDeskRow : kDeskEmpty;
    const float foot = undo ? kDeskFoot : 0;
    const float seen = std::max(std::min(l.content, float(kDeskRows) * kDeskRow), 1.f);
    const float shown = std::max(std::min(seen, room - y - foot - 4), std::min(seen, kDeskRow));
    l.list = D2D1::RectF(0, y, kDeskW, y + shown);
    y += shown + (undo ? 0 : 4);
    if (undo) {
        l.foot = D2D1::RectF(kDeskPad, y, kDeskW - kDeskPad, y + foot);
        y += foot;
    }
    l.height = y;
    return l;
}

// The head's buttons, from the right: 0 the first.
inline D2D1_RECT_F DeskHeadButton(int i)
{
    const float right = kDeskW - kDeskPad + 6 - float(i) * (kDeskButton + 2), top = (kDeskHead - kDeskButton) / 2;
    return D2D1::RectF(right - kDeskButton, top, right, top + kDeskButton);
}

// The part of a picture, `w` x `h`, that fills a box of the given shape (its middle, a little more of the top).
inline D2D1_RECT_F DeskCover(float w, float h, float boxW, float boxH)
{
    const float k = std::min(w / boxW, h / boxH), cw = boxW * k, ch = boxH * k;
    const float x = (w - cw) / 2, y = (h - ch) * 0.35f;
    return D2D1::RectF(x, y, x + cw, y + ch);
}

} // namespace wuyou
