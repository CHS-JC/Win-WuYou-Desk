// Where a window is and how its picture is drawn, for the layers that fly windows' pictures over the screen
// (Alt+Tab's switcher, Win+Tab's overview). Screen px unless said.
#pragma once

#include "ui/surface.h"
#include "ui/window_snapshot.h"

#include <windows.h>

#include <string>

namespace wuyou {

// Its frame as it looks: without the invisible resize borders (DWM's extended frame bounds).
bool FrameOf(HWND h, RECT& r);
// The whole of the screen `r` is (most) on.
RECT MonitorRect(const RECT& r);
// Where the window is, or comes back to when it is restored (minimized): its frame.
bool PlaceOf(HWND h, RECT& place);
// Its rectangle's sides less its frame's: the invisible borders. Of one that is seen; hidden, Windows does not say.
RECT BorderOf(HWND h);
// One its app has hidden is placed anew: its frame is `frame` when it is shown again.
void PlaceHidden(HWND h, const RECT& frame, const RECT& border);
// It has the keys (it, or a window of its own over it): it is in front.
bool InFront(HWND h);
// The part of its DWM picture (`source`: DwmQueryThumbnailSourceSize) that is the window as it looks;
// minimized too (the picture from before it went down). `screen` (not minimized): where that part lies.
RECT SourceOf(HWND h, SIZE source, RECT* screen = nullptr);
// A kept picture (window_snapshot.h): its cache key on a surface, and drawn with its window part filling `r`
// (DIP; the image has kPicturePad px around it).
std::wstring StillKey(const WindowPicture& p);
void DrawStill(Canvas& c, const WindowPicture& p, D2D1_RECT_F r, float opacity);
// The soft shadow of the rounded rectangle `r` (DIP), as a blur of it by kShadowBlur DIP would draw it, at
// `alpha`: one image made once, drawn in nine parts. A blur effect on every frame cost the most of each frame.
constexpr float kShadowBlur = 14, kShadowRadius = 10;
void DrawShadow(Canvas& c, D2D1_RECT_F r, float alpha);
// The shadow's image: black, its alpha the rectangle's blurred coverage, 1 px a DIP; kShadowPart px of
// it from each side change, the middle px does not.
constexpr int kShadowReach = 42, kShadowPart = 2 * kShadowReach; // 3 standard deviations; a corner part
const IconImage& ShadowImage();

} // namespace wuyou
