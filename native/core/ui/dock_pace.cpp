#include "ui/dock_pace.h"

namespace wuyou {

namespace {

constexpr LONG kSidePx = 4;

} // namespace

DockPace::DockPace(HINSTANCE instance) : surface_(instance, L"WuYou Dock Pace", false, 0, false, true)
{
    surface_.SetGlassless(true);
    surface_.paint = [this](Canvas& c) {
        odd_ = !odd_; // another picture each time: one like the last need not be shown
        c.halo = false;
        const float side = float(kSidePx) / c.scale;
        c.Fill(D2D1::RectF(0, 0, side, side), 0, D2D1::ColorF(0.5f, 0.5f, 0.5f, odd_ ? 0.012f : 0.004f));
        if (on_)
            c.Continue();
        else
            surface_.Hide(false);
    };
}

void DockPace::Run(bool on, POINT at)
{
    if (on == on_)
        return;
    on_ = on;
    if (on && !surface_.Visible())
        surface_.Show(RECT{at.x, at.y, at.x + kSidePx, at.y + kSidePx}, false, at, false);
    surface_.Invalidate();
}

} // namespace wuyou
