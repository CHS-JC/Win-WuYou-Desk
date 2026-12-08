// Stage Manager on the keyboard: Win and the arrow keys, which Windows uses to snap windows. The stage is
// one combination of windows; the others wait in the strip in their order, like desktops. Win+Left/Right
// put the window in front in a half of the stage, Win+Up/Down bring the combination before/after it.
#include "ui/stage_manager.h"

#include "log.h"

#include <dwmapi.h>

#include <algorithm>
#include <cstdlib>

namespace atrium {

namespace {

constexpr LONG kNear = 12; // px: a frame this close to a half is in it

bool NearRect(const RECT& a, const RECT& b)
{
    return std::abs(a.left - b.left) <= kNear && std::abs(a.top - b.top) <= kNear && std::abs(a.right - b.right) <= kNear &&
           std::abs(a.bottom - b.bottom) <= kNear;
}

bool FrameOf(HWND h, RECT& r) { return SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r))) || GetWindowRect(h, &r); }

} // namespace

// The window itself, top level, if Stage Manager has it on this screen and it can be moved; owned windows
// (dialogs) and the rest keep Windows' own snapping.
HWND StageManager::StageWindowOf(HWND window) const
{
    HWND top = window ? GetAncestor(window, GA_ROOT) : nullptr;
    if (!top || !IsWindowVisible(top) || IsIconic(top) || !IsWindowEnabled(top) || !OnMonitor(top, monitor_) || Transient(top))
        return nullptr;
    const bool ours = std::ranges::any_of(items_, [top](const TaskItem& t) { return std::ranges::find(t.windows, top) != t.windows.end(); });
    return ours ? top : nullptr;
}

// The work area, less the strip's band while it stays out with cards in it (windows keep beside it).
RECT StageManager::StageArea() const
{
    RECT area = WorkArea();
    if (avoid_ && !autoHide_ && !IsRectEmpty(&rect_) && !recent_.empty()) {
        const RECT zone = Zone();
        if (onRight_)
            area.right = std::min(area.right, zone.left);
        else
            area.left = std::max(area.left, zone.right);
    }
    return area;
}

bool StageManager::Half(HWND window, bool right)
{
    HWND h = Active() ? StageWindowOf(window) : nullptr;
    if (!h || !(GetWindowLongPtrW(h, GWL_STYLE) & WS_THICKFRAME))
        return false; // its size is its own: Windows decides
    const RECT area = StageArea();
    const LONG mid = area.left + (area.right - area.left) / 2;
    const RECT leftHalf{area.left, area.top, mid, area.bottom}, rightHalf{mid, area.top, area.right, area.bottom};
    const RECT& target = right ? rightHalf : leftHalf;
    const RECT& other = right ? leftHalf : rightHalf;
    const bool zoomed = IsZoomed(h) != FALSE;
    RECT now{};
    const bool known = !zoomed && FrameOf(h, now);
    if (known && NearRect(now, target)) {
        // In that half already: all of the screen.
        if (GetWindowLongPtrW(h, GWL_STYLE) & WS_MAXIMIZEBOX)
            ShowWindowAsync(h, SW_SHOWMAXIMIZED);
        Log(L"stage: %p fills the screen", h);
        return true;
    }
    // Another window of the stage in that half goes to the other one: the two swap, or it takes the
    // other half when that is free.
    const bool fromOther = known && NearRect(now, other);
    HWND occupant = nullptr;
    bool otherTaken = false;
    for (const TaskItem& t : items_)
        for (HWND w : t.windows) {
            RECT r{};
            BOOL here = TRUE;
            if (w == h || !IsWindowVisible(w) || IsIconic(w) || IsZoomed(w) || !OnMonitor(w, monitor_) || parked_.contains(w) ||
                (desktops_ && SUCCEEDED(desktops_->IsWindowOnCurrentVirtualDesktop(w, &here)) && !here) || !FrameOf(w, r))
                continue;
            if (!occupant && NearRect(r, target))
                occupant = w;
            else if (NearRect(r, other))
                otherTaken = true;
        }
    PlaceStageWindow(h, target);
    if (occupant && (fromOther || !otherTaken))
        PlaceStageWindow(occupant, other);
    Log(L"stage: %p to the %s half%s", h, right ? L"right" : L"left", occupant && (fromOther || !otherTaken) ? L", the window there to the other" : L"");
    return true;
}

void StageManager::PlaceStageWindow(HWND window, const RECT& frame)
{
    if (auto it = up_.find(window); it != up_.end())
        it->second = frame; // where it comes back to, minimized
    EnqueueAction({Action::Kind::Place, window, frame, {}, WorkArea(), onRight_});
}

// The window's visible frame to `frame` (px): maximized, it first gets its normal size back, already
// there; its invisible borders (Windows' resize margins) go around it.
void StageManager::PlaceWindow(HWND h, const RECT& frame)
{
    if (IsZoomed(h) || IsIconic(h)) {
        WINDOWPLACEMENT wp{sizeof(wp)};
        if (GetWindowPlacement(h, &wp)) {
            RECT normal = frame; // workspace coordinates
            MONITORINFO mi{sizeof(mi)};
            if (!(GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) && GetMonitorInfoW(MonitorFromRect(&frame, MONITOR_DEFAULTTONEAREST), &mi))
                OffsetRect(&normal, mi.rcMonitor.left - mi.rcWork.left, mi.rcMonitor.top - mi.rcWork.top);
            wp.rcNormalPosition = normal;
            wp.showCmd = SW_SHOWNORMAL;
            wp.flags = 0;
            SetWindowPlacement(h, &wp);
        }
    }
    RECT outer{}, visible{};
    if (!IsWindow(h) || !GetWindowRect(h, &outer))
        return;
    if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &visible, sizeof(visible))))
        visible = outer;
    const LONG l = visible.left - outer.left, t = visible.top - outer.top, r = outer.right - visible.right, b = outer.bottom - visible.bottom;
    SetWindowPos(h, nullptr, frame.left - l, frame.top - t, frame.right - frame.left + l + r, frame.bottom - frame.top + t + b,
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

bool StageManager::Cycle(int dir, HWND window, bool take)
{
    if (!Active())
        return false;
    HWND h = take ? StageWindowOf(window) : nullptr;
    if (take && !h)
        return false; // not a window of the stage's: Windows' own Win+Shift+Up/Down
    // Combinations waiting on another virtual desktop are not this one's neighbours.
    auto shows = [this](const Set& set) {
        return std::ranges::any_of(parked_, [&](const auto& kv) {
            BOOL here = TRUE;
            return HasKey(set, kv.second.key) && IsWindow(kv.first) &&
                   (!desktops_ || FAILED(desktops_->IsWindowOnCurrentVirtualDesktop(kv.first, &here)) || here);
        });
    };
    const int at = StageNeighbour(recent_, slot_, dir, shows);
    if (at < 0 && !take) {
        Log(L"stage: no combination %s this one", dir < 0 ? L"before" : L"after");
        return true; // the first or the last: nothing else happens
    }
    Set next = at >= 0 ? recent_[size_t(at)] : Set{};
    // Where its pictures are in the strip now: they fly from there.
    std::unordered_map<HWND, Pose> from;
    for (const Entry& e : entries_)
        if (std::ranges::any_of(e.keys, [&](const std::wstring& k) { return HasKey(next, k); }))
            for (HWND w : e.windows)
                if (Pose pose; StripPose(w, pose))
                    from[w] = pose;
    if (take) {
        // The window goes along: it leaves this combination (a combination of its own when there is
        // none that way).
        auto item = std::ranges::find_if(items_, [h](const TaskItem& t) { return std::ranges::find(t.windows, h) != t.windows.end(); });
        if (item == items_.end())
            return false;
        std::erase(stage_, item->key);
        RemoveKeysFromRecent(Set{item->key});
        next.push_back(item->key);
    }
    Log(L"stage: Win+%s%s: combination %s", take ? L"Shift+" : L"", dir < 0 ? L"Up" : L"Down", at >= 0 ? L"next to this one" : L"of its own");
    pending_ = next;
    pendingUntil_ = GetTickCount64() + kPendingMs + ULONGLONG(kFlightMs);
    hover_ = pressed_ = -1;
    Stage(next, false, h, true, &from, dir < 0);
    Rebuild();
    return true;
}

} // namespace atrium
