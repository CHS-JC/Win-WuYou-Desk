// Where a window lies in what Windows.Graphics.Capture gives of it. Its picture starts at the window's visible frame
// (DWMWA_EXTENDED_FRAME_BOUNDS), without the invisible borders its window rectangle has; a few windows come whole.
#pragma once

#include <windows.h>

#include <cstdlib>

namespace wuyou {

enum class CaptureOf { Frame, Window, Other };

// content: the captured frame's ContentSize as the window had those two rectangles.
inline CaptureOf CaptureOrigin(SIZE content, const RECT& window, const RECT& frame)
{
    const auto fits = [&](const RECT& r) { return std::abs(r.right - r.left - content.cx) <= 2 && std::abs(r.bottom - r.top - content.cy) <= 2; };
    return fits(frame) ? CaptureOf::Frame : fits(window) ? CaptureOf::Window : CaptureOf::Other;
}

} // namespace wuyou
