// Where a window is and how its picture is drawn, for the layers that fly windows' pictures over the screen
// (Alt+Tab's switcher, Win+Tab's overview). Screen px unless said.
#pragma once

#include "ui/surface.h"
#include "ui/window_snapshot.h"

#include <windows.h>

#include <string>

namespace atrium {

// Its frame as it looks: without the invisible resize borders (DWM's extended frame bounds).
bool FrameOf(HWND h, RECT& r);
// The whole of the screen `r` is (most) on.
RECT MonitorRect(const RECT& r);
// Where the window is, or comes back to when it is restored (minimized): its frame.
bool PlaceOf(HWND h, RECT& place);
// It has the keys (it, or a window of its own over it): it is in front.
bool InFront(HWND h);
// The part of its DWM picture (`source`: DwmQueryThumbnailSourceSize) that is the window as it looks;
// minimized too (the picture from before it went down). `screen` (not minimized): where that part lies.
RECT SourceOf(HWND h, SIZE source, RECT* screen = nullptr);
// A kept picture (window_snapshot.h): its cache key on a surface, and drawn with its window part filling `r`
// (DIP; the image has kPicturePad px around it).
std::wstring StillKey(const WindowPicture& p);
void DrawStill(Canvas& c, const WindowPicture& p, D2D1_RECT_F r, float opacity);

} // namespace atrium
