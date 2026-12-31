// The margin a bar that stays in view keeps free on the other three sides of its screen (shell/screen_air.h), as strips
// of the work area like the bar's own: Windows lays maximized windows out inside them by itself, and gives the room back
// when WuYou goes, however it goes.
#pragma once

#include "bar_edge.h"
#include "ui/menu_bar_appbar.h"

#include <windows.h>

#include <array>

namespace wuyou {

struct BarAirWant {
    HMONITOR monitor = nullptr;
    RECT screen{};
    BarEdge edge = BarEdge::Bottom; // the bar's: its own strip holds the margin there
    int bar = 0;                    // px the bar keeps at its edge, the margin included
    int air = 0;                    // px; 0: none
    bool left = true, right = true; // false: something else keeps its room at that side

    bool operator==(const BarAirWant& o) const
    {
        return monitor == o.monitor && EqualRect(&screen, &o.screen) && edge == o.edge && bar == o.bar && air == o.air && left == o.left && right == o.right;
    }
};

// The strip at `side`; empty: none there. Those at the left and the right end where those at the top and bottom begin.
RECT BarAirBounds(const BarAirWant& want, BarEdge side);
RECT BarAirInsets(const BarAirWant& want);
// The room of all of them, the bar's own strip included, px on each side.
RECT BarStripInsets(const BarAirWant& want);
// The work area with the strips of `want` instead of those of `had`.
RECT BarWorkAhead(const RECT& work, const BarAirWant& had, const BarAirWant& want);

class BarAir {
public:
    BarAir() = default;
    ~BarAir();
    BarAir(const BarAir&) = delete;
    BarAir& operator=(const BarAir&) = delete;

    void Keep(const BarAirWant& want); // as it was: nothing is asked again
    void Drop();
    void Renew(); // the shell is another one now, or another bar took its place: asked anew the next time
    bool NeedsRefresh() const;

private:
    struct Side {
        HWND window = nullptr; // never shown; a strip needs one of its own
        AppBarStrip strip;
        AppBarCalm calm;
    };
    static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l);
    void Give(Side& side);
    void Take(BarEdge edge, bool again);

    std::array<Side, 4> sides_; // in BarEdge's order
    BarAirWant want_;
    bool renew_ = false;
};

} // namespace wuyou
