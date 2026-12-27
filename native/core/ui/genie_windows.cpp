#include "ui/genie_windows.h"

#include <dwmapi.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>
#include <vector>

namespace wuyou::genie {

namespace {

bool CaptionButton(int hit) { return hit == HTMINBUTTON || hit == HTMAXBUTTON || hit == HTCLOSE; }

int AskHit(HWND window, POINT pt)
{
    DWORD_PTR hit = HTNOWHERE;
    if (!SendMessageTimeoutW(window, WM_NCHITTEST, 0, MAKELPARAM(pt.x, pt.y), SMTO_ABORTIFHUNG, 25, &hit))
        return HTNOWHERE;
    return int(static_cast<LRESULT>(hit));
}

bool AppsDark()
{
    DWORD light = 1, size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr,
                 &light, &size);
    return light == 0;
}

} // namespace

CaptionZone CaptionZoneOf(HWND window, const RECT& frame)
{
    const float s = float(GetDpiForWindow(window)) / 96.f;
    const RECT zone{frame.right - LONG(200 * s), frame.top, frame.right, frame.top + LONG(56 * s)};
    CaptionZone z;
    IntersectRect(&z.buttons, &zone, &frame);
    z.band = RECT{frame.right - LONG(360 * s), frame.top - LONG(40 * s), frame.right + LONG(40 * s), frame.top + LONG(120 * s)};
    return z;
}

bool QueryTransitionsDisabled(HWND h, BOOL& disabled)
{
    disabled = FALSE;
    return SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_TRANSITIONS_FORCEDISABLED, &disabled, sizeof(disabled)));
}

void SetTransitionsDisabled(HWND h, bool disabled)
{
    const BOOL off = disabled ? TRUE : FALSE;
    DwmSetWindowAttribute(h, DWMWA_TRANSITIONS_FORCEDISABLED, &off, sizeof(off));
}

bool IsSnapped(HWND h)
{
    using Fn = BOOL(WINAPI*)(HWND);
    static const auto kArranged = reinterpret_cast<Fn>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "IsWindowArranged"));
    return kArranged && kArranged(h);
}

bool UsedSince(ULONGLONG tick)
{
    LASTINPUTINFO last{sizeof(last)};
    if (!GetLastInputInfo(&last))
        return true;
    const DWORD idle = GetTickCount() - last.dwTime;
    return GetTickCount64() - idle > tick;
}

bool IsWindowCloaked(HWND h)
{
    BOOL cloaked = FALSE;
    return SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != FALSE;
}

bool StoreFrame(HWND h)
{
    wchar_t cls[32] = {};
    return GetClassNameW(h, cls, int(std::size(cls))) && !wcscmp(cls, L"ApplicationFrameWindow");
}

bool OffScreen(HWND h)
{
    if (!IsWindow(h) || !IsWindowVisible(h) || IsWindowCloaked(h))
        return true;
    constexpr LONG kParked = -30000; // Windows parks minimized windows at -32000
    RECT r{};
    return IsIconic(h) && (!GetWindowRect(h, &r) || (r.left <= kParked && r.top <= kParked));
}

RECT Frame(HWND h)
{
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r))))
        GetWindowRect(h, &r);
    return r;
}

RECT MonitorRect(const RECT& r)
{
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi);
    return mi.rcMonitor;
}

int LargePictureMax(HWND h, bool sharp)
{
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi))
        return 1600;
    const LONG side = std::max(mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top);
    return std::clamp(int(side), 1600, sharp ? 7680 : 3840);
}

// `under` is `window` or one of its own (a WeCom window's own root owner is a hidden one).
static bool BelongsTo(HWND under, HWND window) { return GetAncestor(under, GA_ROOT) == window || GetAncestor(under, GA_ROOTOWNER) == window; }

int CaptionHit(HWND window, POINT pt)
{
    const int hit = AskHit(window, pt);
    if (CaptionButton(hit))
        return hit;
    const HWND under = WindowFromPoint(pt);
    if (!under || under == window || !BelongsTo(under, window))
        return hit;
    const int inner = AskHit(under, pt);
    return CaptionButton(inner) ? inner : hit;
}

bool PressedOn(HWND window, POINT pt)
{
    const HWND under = WindowFromPoint(pt);
    return window && under && BelongsTo(under, window);
}

bool InButton(const RECT& button, const RECT& probed, const RECT& frame, POINT pt)
{
    if (IsRectEmpty(&button) || !SameSize(probed, frame))
        return false;
    const LONG x = pt.x - frame.right, y = pt.y - frame.top;
    return x >= button.left && x < button.right && y >= button.top && y < button.bottom;
}

bool SameSize(const RECT& a, const RECT& b)
{
    return std::abs((a.right - a.left) - (b.right - b.left)) <= 2 && std::abs((a.bottom - a.top) - (b.bottom - b.top)) <= 2;
}

bool FullscreenLike(HWND window, const RECT& frame)
{
    const RECT m = MonitorRect(frame);
    return !IsZoomed(window) && frame.left <= m.left && frame.top <= m.top && frame.right >= m.right && frame.bottom >= m.bottom;
}

RECT ComebackFrame(HWND h, bool& maximized)
{
    WINDOWPLACEMENT wp{sizeof(wp)};
    maximized = false;
    if (!GetWindowPlacement(h, &wp))
        return RECT{};
    RECT r = wp.rcNormalPosition;
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi))
        return r;
    if (!(GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW))
        OffsetRect(&r, mi.rcWork.left - mi.rcMonitor.left, mi.rcWork.top - mi.rcMonitor.top);
    if (wp.flags & WPF_RESTORETOMAXIMIZED) {
        maximized = true;
        return mi.rcWork;
    }
    if (GetWindowLongPtrW(h, GWL_STYLE) & WS_THICKFRAME) {
        const UINT dpi = GetDpiForWindow(h);
        const int b = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi) - 1;
        if (r.right - r.left > 4 * b && r.bottom - r.top > 4 * b) {
            r.left += b;
            r.right -= b;
            r.bottom -= b;
        }
    }
    return r;
}

std::shared_ptr<const WindowPicture> StandInPicture(const RECT& frame, const IconImage& icon, float corner, float g)
{
    const int fw = frame.right - frame.left, fh = frame.bottom - frame.top;
    if (fw < 16 || fh < 16)
        return nullptr;
    const int w = std::max(8, int(std::lround(fw * g))), h = std::max(8, int(std::lround(fh * g)));
    const uint8_t tone = AppsDark() ? 0x20 : 0xF3;
    std::vector<uint8_t> px(size_t(w) * h * 4);
    for (size_t i = 0; i < size_t(w) * h; ++i) {
        px[i * 4] = px[i * 4 + 1] = px[i * 4 + 2] = tone;
        px[i * 4 + 3] = 255;
    }
    if (const uint8_t* src = icon.Data(); src && icon.ByteSize() >= size_t(icon.width) * icon.height * 4) {
        const int ox = (w - icon.width) / 2, oy = (h - icon.height) / 2;
        for (int y = std::max(0, -oy); y < icon.height && oy + y < h; ++y)
            for (int x = std::max(0, -ox); x < icon.width && ox + x < w; ++x) {
                const uint8_t* sp = &src[(size_t(y) * icon.width + x) * 4]; // premultiplied
                uint8_t* d = &px[(size_t(oy + y) * w + ox + x) * 4];
                const int inv = 255 - sp[3];
                for (int c = 0; c < 3; ++c)
                    d[c] = uint8_t(std::min(255, sp[c] + d[c] * inv / 255));
            }
    }
    WindowPicture picture = BuildWindowPictureFromBgra(px.data(), w, h, w * 4, w, h, corner, false);
    if (!picture.ok)
        return nullptr;
    return std::make_shared<const WindowPicture>(std::move(picture));
}

} // namespace wuyou::genie

namespace wuyou {

bool IsGenieMinimizableWindow(HWND h)
{
    if (!h || !IsWindow(h) || !IsWindowVisible(h) || IsIconic(h) || genie::IsWindowCloaked(h) || IsHungAppWindow(h))
        return false;
    wchar_t cls[128]{};
    const int clsLen = GetClassNameW(h, cls, ARRAYSIZE(cls));
    if (clsLen <= 0 || IsProtectedGenieWindowClass(std::wstring_view(cls, static_cast<size_t>(clsLen))))
        return false;
    RECT rc{};
    if (!GetWindowRect(h, &rc))
        return false;
    return IsMinimizableWindowCandidate(GetWindowLongPtrW(h, GWL_STYLE), GetWindowLongPtrW(h, GWL_EXSTYLE), GetWindow(h, GW_OWNER) != nullptr,
                                        rc.right - rc.left, rc.bottom - rc.top);
}

} // namespace wuyou
