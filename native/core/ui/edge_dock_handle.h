// Beside the title bar of a docked window (ui/edge_dock.h): says that dragging it away undocks it, as the pointer comes to
// the title bar, and while it is dragged whether letting go does that yet. Never over the window.
#pragma once

#include "motion.h"
#include "ui/surface.h"

#include <windows.h>

namespace wuyou {

class EdgeDockHandle {
public:
    explicit EdgeDockHandle(HINSTANCE instance);
    // frame: the window's; part: how much of the way that undocks it has been dragged, 1: let go now, it is undocked.
    // joins: beside the windows on the stage then.
    void Show(const RECT& frame, const RECT& free, bool right, float part, bool joins);
    void Hide();

private:
    void Paint(Canvas& c);

    Surface surface_;
    RECT place_{};
    bool right_ = true, shown_ = false;
    bool before_ = true; // left of the window
    bool joins_ = false;
    float part_ = 0;
    motion::Follow seen_, free_;
};

} // namespace wuyou
