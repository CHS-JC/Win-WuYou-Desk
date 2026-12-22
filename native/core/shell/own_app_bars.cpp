#include "shell/own_app_bars.h"

#include "shell/shell_taskbar.h"

#include <algorithm>
#include <mutex>

namespace wuyou {

namespace {

std::mutex g_mutex;
AppBarTable g_table;

bool Meets(const RECT& a, const RECT& b)
{
    RECT both{};
    return IntersectRect(&both, &a, &b) != FALSE;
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
                p.changed |= SystemParametersInfoW(SPI_SETWORKAREA, 0, &free, 0) != FALSE;
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&pass));
    if (pass.changed && tell)
        PostMessageW(HWND_BROADCAST, WM_SETTINGCHANGE, SPI_SETWORKAREA, 0);
    return pass.changed;
}

} // namespace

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
    if (changed && ApplyWorkAreas(g_table, true)) // the others may have to move, as Explorer tells them
        for (const AppBarTable::Entry& e : g_table.Entries())
            if (e.window != abd.hWnd && e.notice)
                PostMessageW(e.window, e.notice, ABN_POSCHANGED, 0);
    return true;
}

} // namespace wuyou
