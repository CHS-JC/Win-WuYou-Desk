#include "shell/stage_aside.h"

#include <algorithm>

namespace wuyou::stage_aside {

namespace {

constexpr wchar_t kMark[] = L"WuYou.StageAside";
constexpr LONG kSeenPx = 6;  // less of it on a screen than that is none of it
constexpr LONG kNearPx = 12; // as good as there: apps take steps

bool Home(HWND window, RECT& home)
{
    const HANDLE mark = GetPropW(window, kMark);
    home = mark ? Unpack(uint64_t(reinterpret_cast<uintptr_t>(mark))) : RECT{};
    return mark && home.right > home.left && home.bottom > home.top;
}

// Placements start at the work area's corner, but for tool windows.
POINT PlacementOffset(HWND window, const RECT& r)
{
    MONITORINFO mi{sizeof(mi)};
    if ((GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) || !GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi))
        return {};
    return {mi.rcWork.left - mi.rcMonitor.left, mi.rcWork.top - mi.rcMonitor.top};
}

// Its place as an ordinary window.
void SetNormal(HWND window, RECT home, UINT show)
{
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (!GetWindowPlacement(window, &wp))
        return;
    const POINT offset = PlacementOffset(window, home);
    OffsetRect(&home, -offset.x, -offset.y);
    wp.rcNormalPosition = home;
    wp.showCmd = show;
    wp.flags = (wp.flags & WPF_RESTORETOMAXIMIZED) | WPF_ASYNCWINDOWPLACEMENT;
    SetWindowPlacement(window, &wp);
}

bool Unseen(RECT r)
{
    InflateRect(&r, -kSeenPx, -kSeenPx);
    return r.right > r.left && r.bottom > r.top && !MonitorFromRect(&r, MONITOR_DEFAULTTONULL);
}

// Nothing read is no reason to act.
bool Near(const RECT& is, const RECT& to)
{
    return IsRectEmpty(&is) || (std::abs(is.left - to.left) <= kNearPx && std::abs(is.top - to.top) <= kNearPx && std::abs(is.right - to.right) <= kNearPx &&
                                std::abs(is.bottom - to.bottom) <= kNearPx);
}

} // namespace

RECT NormalOf(HWND window)
{
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (!GetWindowPlacement(window, &wp))
        return {};
    const POINT offset = PlacementOffset(window, wp.rcNormalPosition);
    OffsetRect(&wp.rcNormalPosition, offset.x, offset.y);
    return wp.rcNormalPosition;
}

// One that is maximized stays so as it is moved: to where Windows has it then, its sizing borders over the edges.
void FitMaximized(HWND window, const RECT& on)
{
    RECT is{};
    MONITORINFO mi{sizeof(mi)};
    if (!IsZoomed(window) || !GetWindowRect(window, &is) || !Unseen(is) || !GetMonitorInfoW(MonitorFromRect(&on, MONITOR_DEFAULTTONEAREST), &mi))
        return;
    const UINT dpi = GetDpiForWindow(window);
    const bool borders = (GetWindowLongPtrW(window, GWL_STYLE) & WS_THICKFRAME) != 0;
    const int over = borders ? GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi) : 0;
    RECT to = mi.rcWork;
    InflateRect(&to, over, over);
    SetWindowPos(window, nullptr, to.left, to.top, to.right - to.left, to.bottom - to.top,
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
}

bool Settled(HWND window, const RECT& normal)
{
    if (IsIconic(window) || IsZoomed(window)) {
        if (const RECT is = NormalOf(window); !Near(is, normal))
            return false;
    }
    RECT is{};
    return IsIconic(window) || !GetWindowRect(window, &is) || !Unseen(is);
}

void Settle(HWND window, const RECT& normal)
{
    if (IsIconic(window)) {
        SetNormal(window, normal, SW_SHOWMINNOACTIVE);
    } else if (IsZoomed(window)) {
        if (const RECT at = NormalOf(window); !Near(at, normal))
            SetNormal(window, normal, SW_SHOWMAXIMIZED);
        FitMaximized(window, normal);
    } else {
        SetWindowPos(window, nullptr, normal.left, normal.top, normal.right - normal.left, normal.bottom - normal.top,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
    }
}

bool Mark(HWND window, const RECT& home) { return Packs(home) && SetPropW(window, kMark, reinterpret_cast<HANDLE>(uintptr_t(Pack(home)))) != FALSE; }

void Unmark(HWND window) { RemovePropW(window, kMark); }

bool Is(HWND window) { return GetPropW(window, kMark) != nullptr; }

void PutOwned(HWND window, const RECT& beside, const RECT& home)
{
    struct Look {
        HWND owner;
        RECT beside, home;
    } args{window, beside, home};
    EnumWindows(
        [](HWND w, LPARAM l) -> BOOL {
            const Look& look = *reinterpret_cast<const Look*>(l);
            RECT r{}, both{};
            if (GetWindow(w, GW_OWNER) != look.owner || !IsWindowVisible(w) || IsIconic(w) || !GetWindowRect(w, &r) || !IntersectRect(&both, &r, &look.beside))
                return TRUE;
            if (!Unseen(r))
                return TRUE;
            MONITORINFO mi{sizeof(mi)};
            if (!GetMonitorInfoW(MonitorFromRect(&look.home, MONITOR_DEFAULTTONEAREST), &mi))
                return TRUE;
            const LONG wide = r.right - r.left, tall = r.bottom - r.top;
            const LONG x = std::max(std::min((look.home.left + look.home.right - wide) / 2, mi.rcWork.right - wide), mi.rcWork.left);
            const LONG y = std::max(std::min((look.home.top + look.home.bottom - tall) / 2, mi.rcWork.bottom - tall), mi.rcWork.top);
            SetWindowPos(w, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&args));
}

void Put(HWND window, bool zoomed)
{
    RECT home{};
    if (!IsWindow(window) || !Home(window, home))
        return;
    if (RECT is{}; !IsIconic(window) && GetWindowRect(window, &is))
        PutOwned(window, is, home);
    if (IsIconic(window)) {
        if (!zoomed)
            SetNormal(window, home, SW_SHOWMINNOACTIVE);
    } else if (IsZoomed(window) && !zoomed) {
        SetNormal(window, home, SW_SHOWMAXIMIZED);
    } else if (zoomed == (IsZoomed(window) != FALSE)) { // else: an ordinary window again, where that is
        SetWindowPos(window, nullptr, home.left, home.top, home.right - home.left, home.bottom - home.top,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
    }
    Unmark(window);
}

void Sweep()
{
    EnumWindows(
        [](HWND window, LPARAM) -> BOOL {
            if (!Is(window))
                return TRUE;
            WINDOWPLACEMENT wp{sizeof(wp)};
            const bool zoomed = IsZoomed(window) || (IsIconic(window) && GetWindowPlacement(window, &wp) && (wp.flags & WPF_RESTORETOMAXIMIZED));
            Put(window, zoomed);
            return TRUE;
        },
        0);
}

} // namespace wuyou::stage_aside
