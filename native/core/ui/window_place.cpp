#include "ui/window_place.h"

#include "ui/window_preview.h"

#include <dwmapi.h>

#include <cmath>
#include <cstdint>

namespace atrium {

bool FrameOf(HWND h, RECT& r)
{
    return (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r))) || GetWindowRect(h, &r)) && r.right > r.left && r.bottom > r.top;
}

RECT MonitorRect(const RECT& r)
{
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi);
    return mi.rcMonitor;
}

// Where the window is, or comes back to when it is restored (minimized): its frame, screen px. Its placement
// is of the whole window, the invisible resize borders on its sides and bottom included, in its work area's
// coordinates (stage_windows.cpp, PlaceDown); maximized again, it fills its work area.
bool PlaceOf(HWND h, RECT& place)
{
    if (!IsIconic(h))
        return FrameOf(h, place);
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (!GetWindowPlacement(h, &wp))
        return false;
    RECT r = wp.rcNormalPosition;
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi))
        return false;
    if (wp.flags & WPF_RESTORETOMAXIMIZED) {
        place = mi.rcWork;
        return true;
    }
    if (!(GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW))
        OffsetRect(&r, mi.rcWork.left - mi.rcMonitor.left, mi.rcWork.top - mi.rcMonitor.top);
    if (GetWindowLongPtrW(h, GWL_STYLE) & WS_THICKFRAME) {
        const UINT dpi = GetDpiForWindow(h);
        const int b = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
        if (r.right - r.left > 2 * b && r.bottom - r.top > b)
            r = RECT{r.left + b, r.top, r.right - b, r.bottom - b};
    }
    place = r;
    return r.right > r.left && r.bottom > r.top;
}

bool InFront(HWND h)
{
    const HWND fg = GetForegroundWindow();
    return h && fg && (fg == h || GetAncestor(fg, GA_ROOTOWNER) == GetAncestor(h, GA_ROOTOWNER));
}

// The part of a window's DWM picture that is the window as it looks. Minimized, the picture is the one from
// before (the window's whole rect), which ThumbnailSourceRect cannot measure: its invisible resize borders, at
// its sides and bottom (maximized, all round), are known from its style and DPI.
RECT SourceOf(HWND h, SIZE source, RECT* screen)
{
    const RECT whole{0, 0, source.cx, source.cy};
    if (!IsIconic(h))
        return ThumbnailSourceRect(h, source, screen);
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (!(GetWindowLongPtrW(h, GWL_STYLE) & WS_THICKFRAME) || !GetWindowPlacement(h, &wp))
        return whole;
    const UINT dpi = GetDpiForWindow(h);
    const int b = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
    const bool maximized = (wp.flags & WPF_RESTORETOMAXIMIZED) != 0;
    LONG w = wp.rcNormalPosition.right - wp.rcNormalPosition.left;
    if (maximized) {
        MONITORINFO mi{sizeof(mi)};
        if (!GetMonitorInfoW(MonitorFromRect(&wp.rcNormalPosition, MONITOR_DEFAULTTONEAREST), &mi))
            return whole;
        w = mi.rcWork.right - mi.rcWork.left + 2 * b;
    }
    if (w <= 2 * b)
        return whole;
    const LONG t = LONG(std::lround(double(b) * double(source.cx) / double(w)));
    const RECT r{t, maximized ? t : 0, source.cx - t, source.cy - t};
    return r.right > r.left && r.bottom > r.top ? r : whole;
}

std::wstring StillKey(const WindowPicture& p) { return L"switch|still|" + std::to_wstring(reinterpret_cast<uintptr_t>(&p)); }

// A kept picture (window_snapshot.h) drawn with its window part filling `r`: the image has kPicturePad px around it.
void DrawStill(Canvas& c, const WindowPicture& p, D2D1_RECT_F r, float opacity)
{
    if (p.image.Empty() || p.width <= 0 || p.height <= 0)
        return;
    const float kx = (r.right - r.left) / float(p.width), ky = (r.bottom - r.top) / float(p.height);
    const float px = float(kPicturePad) * kx, py = float(kPicturePad) * ky;
    c.Image(StillKey(p), p.image, D2D1::RectF(r.left - px, r.top - py, r.right + px, r.bottom + py), opacity);
}

} // namespace atrium
