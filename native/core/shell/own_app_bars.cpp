#include "shell/own_app_bars.h"

#include "log.h"
#include "shell/patient_call.h"
#include "shell/shell_taskbar.h"

#include <dwmapi.h>

#include <algorithm>
#include <mutex>
#include <span>
#include <utility>
#include <vector>

namespace wuyou {

namespace {

std::mutex g_mutex;
AppBarTable g_table;
int g_together = 0;             // AppBarsTogether
std::vector<HWND> g_late;       // whose strips changed meanwhile

bool Meets(const RECT& a, const RECT& b)
{
    RECT both{};
    return IntersectRect(&both, &a, &b) != FALSE;
}

// Windows fits every maximized window into it before this returns, and waits for their apps.
bool SetWorkArea(RECT& work)
{
    BOOL set = FALSE;
    PatientCall(L"Windows' new work area", [&] { set = SystemParametersInfoW(SPI_SETWORKAREA, 0, &work, 0); });
    return set != FALSE;
}

bool Upright(UINT edge) { return edge == ABE_LEFT || edge == ABE_RIGHT; }

RECT BoundsAt(const RECT& at)
{
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromRect(&at, MONITOR_DEFAULTTONEAREST), &mi);
    return mi.rcMonitor;
}

// Each display's work area as the strips leave it; whether one changed. The word goes round by a posted message:
// SPIF_SENDCHANGE would wait for every window there is.
bool ApplyWorkAreas(const AppBarTable& table, bool tell)
{
    struct Pass {
        const AppBarTable& table;
        bool changed = false;
    } pass{table};
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR monitor, HDC, LPRECT, LPARAM l) -> BOOL {
            auto& p = *reinterpret_cast<Pass*>(l);
            MONITORINFO mi{sizeof(mi)};
            if (!GetMonitorInfoW(monitor, &mi))
                return TRUE;
            RECT free = p.table.Free(mi.rcMonitor);
            if (!EqualRect(&free, &mi.rcWork))
                p.changed |= SetWorkArea(free);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&pass));
    if (pass.changed && tell) {
        PostMessageW(HWND_BROADCAST, WM_SETTINGCHANGE, SPI_SETWORKAREA, 0);
        RefitMaximized(true); // Explorer sees to it otherwise
    }
    return pass.changed;
}

// The others may have to move, as Explorer tells them.
void TellOthers(std::span<const HWND> changed)
{
    for (const AppBarTable::Entry& e : g_table.Entries())
        if (e.notice && std::ranges::find(changed, e.window) == changed.end())
            PostMessageW(e.window, e.notice, ABN_POSCHANGED, 0);
}

} // namespace

AppBarsTogether::AppBarsTogether()
{
    ++AsidesHere().depth;
    std::lock_guard lock(g_mutex);
    ++g_together;
}

AppBarsTogether::~AppBarsTogether()
{
    if (AsideTogether& here = AsidesHere(); --here.depth == 0)
        here.aside.reset();
    std::lock_guard lock(g_mutex);
    if (--g_together > 0 || g_late.empty())
        return;
    const std::vector<HWND> changed = std::exchange(g_late, {});
    if (g_appBarHost.load() && ApplyWorkAreas(g_table, true))
        TellOthers(changed);
}

bool AppBarTable::Add(HWND window, UINT notice)
{
    if (std::ranges::find(entries_, window, &Entry::window) != entries_.end())
        return false;
    entries_.push_back({window, notice});
    return true;
}

bool AppBarTable::Remove(HWND window)
{
    return std::erase_if(entries_, [&](const Entry& e) { return e.window == window; }) != 0;
}

RECT AppBarTable::Query(HWND window, UINT edge, RECT wanted, const RECT& bounds) const
{
    for (const Entry& e : entries_) { // the top and the bottom first: a bar at a side ends at them
        if (e.window == window || !Upright(edge) || Upright(e.edge) || !Meets(e.strip, bounds))
            continue;
        if (e.edge == ABE_TOP)
            wanted.top = std::max(wanted.top, e.strip.bottom);
        else
            wanted.bottom = std::min(wanted.bottom, e.strip.top);
    }
    for (const Entry& e : entries_) {
        if (e.window == window)
            break; // those after it make room for it, not it for them
        if (e.edge != edge || !Meets(e.strip, bounds) || !Meets(e.strip, wanted))
            continue;
        switch (edge) {
        case ABE_TOP: OffsetRect(&wanted, 0, e.strip.bottom - wanted.top); break;
        case ABE_BOTTOM: OffsetRect(&wanted, 0, e.strip.top - wanted.bottom); break;
        case ABE_LEFT: OffsetRect(&wanted, e.strip.right - wanted.left, 0); break;
        default: OffsetRect(&wanted, e.strip.left - wanted.right, 0); break;
        }
    }
    return wanted;
}

bool AppBarTable::Set(HWND window, UINT edge, const RECT& strip)
{
    const auto it = std::ranges::find(entries_, window, &Entry::window);
    if (it == entries_.end() || (it->edge == edge && EqualRect(&it->strip, &strip)))
        return false;
    it->edge = edge;
    it->strip = strip;
    return true;
}

RECT AppBarTable::Free(const RECT& bounds) const
{
    RECT free = bounds;
    for (const Entry& e : entries_) {
        if (!Meets(e.strip, bounds))
            continue;
        switch (e.edge) {
        case ABE_TOP: free.top = std::max(free.top, e.strip.bottom); break;
        case ABE_BOTTOM: free.bottom = std::min(free.bottom, e.strip.top); break;
        case ABE_LEFT: free.left = std::max(free.left, e.strip.right); break;
        default: free.right = std::min(free.right, e.strip.left); break;
        }
    }
    return free.left < free.right && free.top < free.bottom ? free : bounds;
}

bool MisfitsWorkArea(const RECT& frame, const RECT& work, const RECT& bounds, bool shrink)
{
    const POINT middle{(frame.left + frame.right) / 2, (frame.top + frame.bottom) / 2};
    if (!PtInRect(&bounds, middle))
        return false;
    const bool isShort = frame.left > work.left + 1 || frame.top > work.top + 1 || frame.right < work.right - 1 || frame.bottom < work.bottom - 1;
    const bool past = frame.left < work.left - 1 || frame.top < work.top - 1 || frame.right > work.right + 1 || frame.bottom > work.bottom + 1;
    return isShort || (shrink && past);
}

void RefitMaximized(bool shrink)
{
    EnumWindows(
        [](HWND w, LPARAM l) -> BOOL {
            const bool shrinkToo = l != 0;
            MONITORINFO mi{sizeof(mi)};
            RECT r{}, f{};
            // Without a caption it is a full-screen window that was maximized before (F11).
            if (!IsWindowVisible(w) || !IsZoomed(w) || IsIconic(w) || (shrinkToo && (GetWindowLongPtrW(w, GWL_STYLE) & WS_CAPTION) != WS_CAPTION) ||
                !GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &mi) || !GetWindowRect(w, &r) ||
                FAILED(DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &f, sizeof(f))))
                return TRUE;
            const RECT& a = mi.rcWork;
            if (!MisfitsWorkArea(f, a, mi.rcMonitor, shrinkToo))
                return TRUE;
            Log(L"chrome: a maximized window did not fit the work area (%ld,%ld,%ld,%ld); fitted", f.left, f.top, f.right, f.bottom);
            SetWindowPos(w, nullptr, r.left + a.left - f.left, r.top + a.top - f.top, (r.right + a.right - f.right) - (r.left + a.left - f.left),
                         (r.bottom + a.bottom - f.bottom) - (r.top + a.top - f.top), SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
            return TRUE;
        },
        LPARAM(shrink));
}

void HoldAppBars(HWND host)
{
    std::lock_guard lock(g_mutex);
    g_table = {};
    g_appBarHost = host;
    ApplyWorkAreas(g_table, false); // the bars take their strips again right after
}

void ReleaseAppBars(bool whole)
{
    std::lock_guard lock(g_mutex);
    if (!g_appBarHost.exchange(nullptr))
        return;
    g_table = {};
    if (whole)
        ApplyWorkAreas(g_table, false);
}

void RenewWorkAreas()
{
    std::lock_guard lock(g_mutex);
    if (g_appBarHost.load())
        ApplyWorkAreas(g_table, true);
}

void SettleWorkArea(HMONITOR monitor, const RECT& work)
{
    MONITORINFO mi{sizeof(mi)};
    if (g_appBarHost.load() || !GetMonitorInfoW(monitor, &mi) || EqualRect(&mi.rcWork, &work))
        return;
    RECT want = work;
    if (!SetWorkArea(want))
        return;
    Log(L"bar: the work area (%ld,%ld,%ld,%ld) set ahead of Explorer, which had (%ld,%ld,%ld,%ld)", work.left, work.top, work.right, work.bottom,
        mi.rcWork.left, mi.rcWork.top, mi.rcWork.right, mi.rcWork.bottom);
    PostMessageW(HWND_BROADCAST, WM_SETTINGCHANGE, SPI_SETWORKAREA, 0);
    RefitMaximized(true);
}

bool AnswerAppBar(DWORD message, APPBARDATA& abd, UINT_PTR& out)
{
    std::lock_guard lock(g_mutex);
    out = TRUE;
    bool changed = false;
    switch (message) {
    case ABM_NEW: out = g_table.Add(abd.hWnd, abd.uCallbackMessage); return true;
    case ABM_REMOVE: changed = g_table.Remove(abd.hWnd); break;
    case ABM_QUERYPOS: abd.rc = g_table.Query(abd.hWnd, abd.uEdge, abd.rc, BoundsAt(abd.rc)); return true;
    case ABM_SETPOS:
        abd.rc = g_table.Query(abd.hWnd, abd.uEdge, abd.rc, BoundsAt(abd.rc));
        changed = g_table.Set(abd.hWnd, abd.uEdge, abd.rc);
        break;
    default: return false;
    }
    if (changed && g_together > 0)
        g_late.push_back(abd.hWnd);
    else if (changed && ApplyWorkAreas(g_table, true))
        TellOthers(std::span<const HWND>(&abd.hWnd, 1));
    return true;
}

} // namespace wuyou
