#include "ui/window_place.h"

#include "ui/window_preview.h"

#include <dwmapi.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace wuyou {

bool FrameOf(HWND h, RECT& r)
{
    return (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r))) || GetWindowRect(h, &r)) && r.right > r.left && r.bottom > r.top;
}

RECT BorderOf(HWND h)
{
    RECT window{}, frame{};
    if (!GetWindowRect(h, &window) || !FrameOf(h, frame))
        return RECT{};
    return RECT{window.left - frame.left, window.top - frame.top, window.right - frame.right, window.bottom - frame.bottom};
}

void PlaceHidden(HWND h, const RECT& frame, const RECT& border)
{
    const RECT to{frame.left + border.left, frame.top + border.top, frame.right + border.right, frame.bottom + border.bottom};
    if (IsWindow(h) && !IsIconic(h) && !IsZoomed(h))
        SetWindowPos(h, nullptr, to.left, to.top, to.right - to.left, to.bottom - to.top,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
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

const IconImage& ShadowImage()
{
    static const IconImage image = [] {
        // The rectangle kShadowReach in from every side (85 across: its sides far enough apart not to darken
        // each other's edges), its corners rounded, its coverage sampled 4 x 4 a px; then blurred, rows first.
        const int n = 2 * kShadowPart + 1;
        const auto at = [n](int x, int y) { return size_t(y) * size_t(n) + size_t(x); };
        std::vector<float> a(size_t(n) * size_t(n)), b(a.size());
        const float lo = float(kShadowReach), hi = float(n - kShadowReach), r = kShadowRadius;
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                int in = 0;
                for (int sy = 0; sy < 4; ++sy)
                    for (int sx = 0; sx < 4; ++sx) {
                        const float px = float(x) + (float(sx) + 0.5f) / 4, py = float(y) + (float(sy) + 0.5f) / 4;
                        if (px < lo || px > hi || py < lo || py > hi)
                            continue;
                        const float cx = std::clamp(px, lo + r, hi - r), cy = std::clamp(py, lo + r, hi - r);
                        in += (px - cx) * (px - cx) + (py - cy) * (py - cy) <= r * r ? 1 : 0;
                    }
                a[at(x, y)] = float(in) / 16;
            }
        std::array<float, 2 * kShadowReach + 1> k{};
        float sum = 0;
        for (int i = -kShadowReach; i <= kShadowReach; ++i)
            sum += k[size_t(i + kShadowReach)] = std::exp(-float(i * i) / (2 * kShadowBlur * kShadowBlur));
        for (float& w : k)
            w /= sum;
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                float v = 0;
                for (int i = std::max(-kShadowReach, -x); i <= std::min(kShadowReach, n - 1 - x); ++i)
                    v += k[size_t(i + kShadowReach)] * a[at(x + i, y)];
                b[at(x, y)] = v;
            }
        std::vector<uint8_t> px(size_t(n) * size_t(n) * 4, 0); // black, premultiplied: its alpha only
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                float v = 0;
                for (int i = std::max(-kShadowReach, -y); i <= std::min(kShadowReach, n - 1 - y); ++i)
                    v += k[size_t(i + kShadowReach)] * b[at(x, y + i)];
                px[at(x, y) * 4 + 3] = uint8_t(std::lround(255 * std::clamp(v, 0.f, 1.f)));
            }
        return IconImage(n, n, std::move(px));
    }();
    return image;
}

void DrawShadow(Canvas& c, D2D1_RECT_F r, float alpha)
{
    if (alpha <= 0.004f || r.right <= r.left || r.bottom <= r.top)
        return;
    const IconImage& image = ShadowImage();
    // Its parts' edges on whole px, so that they meet without a seam; a rectangle too small for whole
    // corners has them squeezed.
    const float s = c.scale, reach = float(kShadowReach), part = float(kShadowPart);
    const float l = std::round((r.left - reach) * s), t = std::round((r.top - reach) * s);
    const float rt = std::round((r.right + reach) * s), b = std::round((r.bottom + reach) * s);
    const float pw = std::min(std::round(part * s), std::floor((rt - l) / 2)), ph = std::min(std::round(part * s), std::floor((b - t) / 2));
    const std::array<float, 4> xs{l, l + pw, rt - pw, rt}, ys{t, t + ph, b - ph, b};
    const std::array<float, 4> us{0, part, part + 1, float(image.width)}; // a corner, the middle px, a corner
    for (size_t j = 0; j < 3; ++j)
        for (size_t i = 0; i < 3; ++i)
            if (xs[i + 1] > xs[i] && ys[j + 1] > ys[j])
                c.ImagePart(L"place|shadow", image, D2D1::RectF(us[i], us[j], us[i + 1], us[j + 1]),
                            D2D1::RectF(xs[i] / s, ys[j] / s, xs[i + 1] / s, ys[j + 1] / s), alpha);
}

} // namespace wuyou
