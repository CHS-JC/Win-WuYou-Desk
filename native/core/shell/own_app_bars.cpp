#include "shell/own_app_bars.h"

#include "log.h"
#include "shell/patient_call.h"
#include "shell/shell_taskbar.h"

#include <dwmapi.h>

#include <algorithm>
#include <memory>
#include <mutex>
#include <span>
#include <utility>
#include <vector>

namespace wuyou {

namespace {

// Of what follows, and only while that is read or changed. Never while Windows is told of a work area: that waits for other
// programs, this thread answers meanwhile (PatientCall), and what it does then can ask for a strip again.
std::mutex g_mutex;
AppBarTable g_table;
int g_together = 0;             // AppBarsTogether
std::vector<HWND> g_late;       // whose strips changed meanwhile
bool g_telling = false;         // ApplyWorkAreas is on its way
bool g_changed = false;         // and the strips have changed since
struct Word {
    bool goes = false;      // to all windows: the work area is another one
    std::vector<HWND> from; // and to the other bars: whose strips changed
};
Word g_word; // once Windows knows the last of it
constexpr int kRoundsMost = 4;
constexpr UINT kLaterMs = 60, kOwedMs = 500;
bool g_owed = false; // the word about a work area Windows had not taken yet

bool Meets(const RECT& a, const RECT& b)
{
    RECT both{};
    return IntersectRect(&both, &a, &b) != FALSE;
}

// Windows fits every maximized window into it before this returns, and waits for their apps. `later`: for longer than WuYou
// does, or it was not even asked; to be looked at again.
bool SetWorkArea(const RECT& work, bool& later)
{
    struct Asked {
        RECT work;
        BOOL set;
    };
    const auto asked = std::make_shared<Asked>(Asked{work, FALSE});
    if (!PatientCall(L"Windows' new work area", [asked] { asked->set = SystemParametersInfoW(SPI_SETWORKAREA, 0, &asked->work, 0); })) {
        later = true;
        return false;
    }
    return asked->set != FALSE;
}

bool Upright(UINT edge) { return edge == ABE_LEFT || edge == ABE_RIGHT; }

RECT BoundsAt(const RECT& at)
{
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromRect(&at, MONITOR_DEFAULTTONEAREST), &mi);
    return mi.rcMonitor;
}

// Each display's work area as the strips leave it; whether one changed.
bool TellWorkAreas(const AppBarTable& table, bool& later)
{
    std::vector<std::pair<RECT, RECT>> screens; // and their work areas
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR monitor, HDC, LPRECT, LPARAM l) -> BOOL {
            MONITORINFO mi{sizeof(mi)};
            if (GetMonitorInfoW(monitor, &mi))
                reinterpret_cast<std::vector<std::pair<RECT, RECT>>*>(l)->emplace_back(mi.rcMonitor, mi.rcWork);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&screens));
    bool changed = false;
    for (const auto& [screen, work] : screens)
        if (RECT free = table.Free(screen); !EqualRect(&free, &work))
            changed |= SetWorkArea(free, later);
    return changed;
}

// The others may have to move, as Explorer tells them.
void TellOthers(std::span<const HWND> changed)
{
    std::lock_guard lock(g_mutex);
    for (const AppBarTable::Entry& e : g_table.Entries())
        if (e.notice && std::ranges::find(changed, e.window) == changed.end())
            PostMessageW(e.window, e.notice, ABN_POSCHANGED, 0);
}

// The same for the strips there are, without the lock. Asked again meanwhile, here or by another thread, the one on its way sees
// to that too, and only then does the word go round: by a posted message, as SPIF_SENDCHANGE would wait for every window there
// is. from: whose strips changed; none: nobody else is told, the bars take theirs right after.
void ApplyWorkAreas(bool tell, std::span<const HWND> from = {})
{
    AppBarTable table;
    {
        std::lock_guard lock(g_mutex);
        g_changed = true;
        g_word.goes |= tell;
        g_word.from.insert(g_word.from.end(), from.begin(), from.end());
        if (std::exchange(g_telling, true))
            return;
    }
    bool changed = false, more = false, later = false;
    Word word;
    for (int round = 0;; ++round) {
        {
            std::lock_guard lock(g_mutex);
            more = g_changed && round >= kRoundsMost;
            if (!g_changed || more) {
                g_telling = false;
                word = std::exchange(g_word, {});
                break;
            }
            g_changed = false;
            table = g_table;
        }
        changed |= TellWorkAreas(table, later);
    }
    if (later) { // it has it by then, or is asked once more; and the word goes round then
        const std::lock_guard lock(g_mutex);
        g_owed = true;
        g_word.from.insert(g_word.from.end(), word.from.begin(), word.from.end());
    } else {
        const std::lock_guard lock(g_mutex);
        changed |= std::exchange(g_owed, false);
    }
    if (changed && word.goes) {
        PostMessageW(HWND_BROADCAST, WM_SETTINGCHANGE, SPI_SETWORKAREA, 0);
        RefitMaximized(true); // Explorer sees to it otherwise
    }
    if (changed && !word.from.empty())
        TellOthers(word.from);
    if (more || later) // they never came to rest: the last of it a moment later, and what else is waiting goes first
        SetTimer(nullptr, 0, later ? kOwedMs : kLaterMs, [](HWND, UINT, UINT_PTR id, DWORD) {
            KillTimer(nullptr, id);
            RenewWorkAreas();
        });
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
    std::vector<HWND> changed;
    {
        std::lock_guard lock(g_mutex);
        if (--g_together > 0 || g_late.empty())
            return;
        changed = std::exchange(g_late, {});
    }
    if (g_appBarHost.load())
        ApplyWorkAreas(true, changed);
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
    {
        std::lock_guard lock(g_mutex);
        g_table = {};
        g_appBarHost = host;
    }
    ApplyWorkAreas(false); // the bars take their strips again right after
}

void ReleaseAppBars(bool whole)
{
    {
        std::lock_guard lock(g_mutex);
        if (!g_appBarHost.exchange(nullptr))
            return;
        g_table = {};
    }
    if (whole)
        ApplyWorkAreas(false);
}

void RenewWorkAreas()
{
    if (g_appBarHost.load())
        ApplyWorkAreas(true);
}

void SettleWorkArea(HMONITOR monitor, const RECT& work)
{
    MONITORINFO mi{sizeof(mi)};
    if (g_appBarHost.load() || !GetMonitorInfoW(monitor, &mi) || EqualRect(&mi.rcWork, &work))
        return;
    if (bool later = false; !SetWorkArea(work, later))
        return;
    Log(L"bar: the work area (%ld,%ld,%ld,%ld) set ahead of Explorer, which had (%ld,%ld,%ld,%ld)", work.left, work.top, work.right, work.bottom,
        mi.rcWork.left, mi.rcWork.top, mi.rcWork.right, mi.rcWork.bottom);
    PostMessageW(HWND_BROADCAST, WM_SETTINGCHANGE, SPI_SETWORKAREA, 0);
    RefitMaximized(true);
}

bool AnswerAppBar(DWORD message, APPBARDATA& abd, UINT_PTR& out)
{
    out = TRUE;
    {
        std::lock_guard lock(g_mutex);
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
        if (!changed || g_together > 0)
            return true;
    }
    ApplyWorkAreas(true, std::span<const HWND>(&abd.hWnd, 1));
    return true;
}

} // namespace wuyou
