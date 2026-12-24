// While a docked window slides (ui/dock_slide.h), a frame of our own each frame of the screen. The slide moves only a window
// with a live picture in it; with nothing else drawn on the screen, Windows showed that late: the window stood at the edge
// for a fifth of a second and was all but there in the next frame. Beside a drawn animation the same slide is smooth.
//
// What is drawn is a few pixels at the screen's edge, all but transparent.
#pragma once

#include "ui/surface.h"

#include <windows.h>

namespace wuyou {

class DockPace {
public:
    explicit DockPace(HINSTANCE instance);
    void Run(bool on, POINT at = {}); // at: on the screen's edge, inside it

private:
    Surface surface_;
    bool on_ = false, odd_ = false;
};

} // namespace wuyou
