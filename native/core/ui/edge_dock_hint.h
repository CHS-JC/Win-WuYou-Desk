// What shows while a window is dragged towards the edge it can be docked at (ui/edge_dock.h): first the place it would
// have looks out of the edge, there all of it lies there and says what letting go does.
#pragma once

#include "motion.h"
#include "ui/surface.h"

#include <windows.h>

namespace wuyou {

class EdgeDockHint {
public:
    explicit EdgeDockHint(HINSTANCE instance);
    // place: where the window would be, px. in: let go now, it is docked.
    void Show(const RECT& place, const RECT& screen, bool right, bool in);
    void Hide();

private:
    void Paint(Canvas& c);

    Surface surface_;
    RECT place_{}, area_{};
    bool right_ = true, in_ = false, shown_ = false;
    motion::Follow seen_;
    float out_ = 0, speed_ = 0; // how far the place is out of the edge, 0..1
    double last_ = 0;
};

} // namespace wuyou
