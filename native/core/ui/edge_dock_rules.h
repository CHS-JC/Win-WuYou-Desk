// Where a window docked at the screen's edge goes and when it comes (ui/edge_dock.h): the parts without a window.
#pragma once

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace wuyou {

inline constexpr float kEdgeDockGap = 8;     // DIP between it and what is around it
inline constexpr float kEdgeDockShadow = 40; // DIP a window's shadow reaches: away, that is outside the screen, too

// How large it is, and how far below the top of the free area; px.
struct EdgeDockSize {
    LONG width = 0, height = 0, top = 0;
    bool operator==(const EdgeDockSize&) const = default;
};

// At first as high as there is room and as wide as it was, though no wider than a chat needs.
inline EdgeDockSize EdgeDockFirstSize(const RECT& was, const RECT& free, float scale)
{
    const LONG gap = std::lround(kEdgeDockGap * scale), room = free.right - free.left;
    const LONG least = std::min<LONG>(std::lround(360 * scale), room), most = std::max<LONG>(std::min<LONG>(std::lround(760 * scale), room / 2), least);
    return {std::clamp<LONG>(was.right - was.left, least, most), free.bottom - free.top - 2 * gap, gap};
}

// Its frame while it is seen: at that side of the free area, inside it whatever its size.
inline RECT EdgeDockOut(const EdgeDockSize& size, const RECT& free, bool right, float scale)
{
    const LONG gap = std::lround(kEdgeDockGap * scale);
    const LONG width = std::min(size.width, free.right - free.left - 2 * gap), height = std::min(size.height, free.bottom - free.top - 2 * gap);
    const LONG top = std::clamp(free.top + size.top, free.top + gap, free.bottom - gap - height);
    const LONG left = right ? free.right - gap - width : free.left + gap;
    return RECT{left, top, left + width, top + height};
}

struct EdgeDockAway {
    RECT frame{};
    bool slide = false; // it gets there over its own edge; else another screen lies there, and it goes unseen
};

// Its frame while it is away: outside every screen, and nearest to its own (another one's scale would change its size).
inline EdgeDockAway EdgeDockOutside(const RECT& out, const RECT& screen, std::span<const RECT> screens, bool right, float scale)
{
    const LONG by = std::lround(kEdgeDockShadow * scale), w = out.right - out.left, h = out.bottom - out.top;
    const RECT toRight{screen.right + by, out.top, screen.right + by + w, out.bottom}, toLeft{screen.left - by - w, out.top, screen.left - by, out.bottom};
    const RECT below{out.left, screen.bottom + by, out.right, screen.bottom + by + h}, above{out.left, screen.top - by - h, out.right, screen.top - by};
    const auto clear = [&](const RECT& r) {
        return std::ranges::none_of(screens, [&](const RECT& s) {
            RECT hit{};
            return IntersectRect(&hit, &r, &s) != FALSE;
        });
    };
    const RECT own = right ? toRight : toLeft;
    if (clear(own))
        return {own, true};
    for (const RECT& r : {below, above, right ? toLeft : toRight})
        if (clear(r))
            return {r, false};
    LONG end = screen.right;
    for (const RECT& s : screens)
        end = std::max(end, s.right);
    return {RECT{end + by, out.top, end + by + w, out.bottom}, false};
}

// A window dragged towards the edge it can be docked at. Near: the hint looks out of the edge; In: let go there, it is
// docked. The pointer decides, or the window itself, once most of it is past the edge. (Windows' own splitting of the
// screen, the same gesture, is off meanwhile: shell/window_snap.h.)
enum class EdgeDockPull { None, Near, In };

inline constexpr float kEdgeDockIn = 64, kEdgeDockNear = 280; // DIP from the edge

inline EdgeDockPull EdgeDockDragged(POINT p, const RECT& frame, const RECT& screen, const RECT& free, bool right, bool seam, float scale)
{
    if (!PtInRect(&screen, p) || p.y < free.top || p.y >= free.bottom)
        return EdgeDockPull::None;
    const LONG away = right ? free.right - p.x : p.x - free.left;
    // Another screen beside it: the window is as likely on its way there, only the pointer counts.
    const LONG past = seam ? 0 : right ? frame.right - free.right : free.left - frame.left;
    const float part = float(past) / float(std::max<LONG>(1, frame.right - frame.left));
    if (away <= std::lround(kEdgeDockIn * scale) || part >= 0.5f)
        return EdgeDockPull::In;
    return away <= std::lround(kEdgeDockNear * scale) || part >= 0.12f ? EdgeDockPull::Near : EdgeDockPull::None;
}

// Sized, not moved: one of its corners stands still. (One let out of being maximized changes size and place.)
inline bool EdgeDockSized(const RECT& was, const RECT& is)
{
    if (was.right - was.left == is.right - is.left && was.bottom - was.top == is.bottom - is.top)
        return false;
    return (was.left == is.left || was.right == is.right) && (was.top == is.top || was.bottom == is.bottom);
}

// Dragged away from the edge: as large as it was before it was docked, under the pointer still, on the screen.
inline RECT EdgeDockFreed(const RECT& is, SIZE was, const RECT& work)
{
    const LONG w = std::clamp<LONG>(was.cx, 1, work.right - work.left), h = std::clamp<LONG>(was.cy, 1, work.bottom - work.top);
    const LONG left = std::clamp<LONG>((is.left + is.right - w) / 2, work.left, work.right - w), top = std::clamp<LONG>(is.top, work.top, work.bottom - h);
    return RECT{left, top, left + w, top + h};
}

// The pointer there calls a window docked at the edge. Not in the corner, where a maximized window has its close button.
inline bool EdgeDockCalls(LONG y, const RECT& work, float scale) { return y >= work.top + std::lround(56 * scale) && y < work.bottom; }

// Several are docked at one edge, and each has all of it: the pointer calls the one that is out, else the one used last.
struct EdgeDockTurn {
    bool out = false;
    ULONGLONG usedAt = 0;
};
inline int EdgeDockLatest(std::span<const EdgeDockTurn> there)
{
    int best = -1;
    for (size_t i = 0; i < there.size(); ++i)
        if (best < 0 || std::pair(there[i].out, there[i].usedAt) > std::pair(there[size_t(best)].out, there[size_t(best)].usedAt))
            best = int(i);
    return best;
}

// Their icons beside the one that is out (ui/edge_dock_tabs.h), DIP: one each `kEdgeDockTab`, from the top.
inline constexpr float kEdgeDockTabs = 56, kEdgeDockTab = 48, kEdgeDockTabsPad = 6;

inline RECT EdgeDockTabsAt(const RECT& out, const RECT& free, int count, bool right, float scale)
{
    const LONG gap = std::lround(kEdgeDockGap * scale), w = std::lround(kEdgeDockTabs * scale);
    const LONG h = std::min<LONG>(std::lround((kEdgeDockTab * float(count) + 2 * kEdgeDockTabsPad) * scale), free.bottom - free.top);
    // No room beside a window that wide: over its border.
    const LONG left = right ? std::max(out.left - gap - w, free.left + gap) : std::min(out.right + gap, free.right - gap - w);
    const LONG top = std::clamp((out.top + out.bottom - h) / 2, free.top, free.bottom - h);
    return RECT{left, top, left + w, top + h};
}

inline int EdgeDockTabAt(LONG y, int count, float scale) // y: px from their top
{
    const float at = (float(y) / scale - kEdgeDockTabsPad) / kEdgeDockTab;
    return at < 0 || at >= float(count) ? -1 : int(at);
}

inline int EdgeDockNext(int current, int count, bool down) { return count <= 0 ? -1 : (current + (down ? 1 : count - 1)) % count; }

// The pointer resting on the edge calls the window. A button pressed there is for what lies there (a scroll bar): none
// is called until the pointer has left it. One pressed elsewhere brings something along, to be dropped on the window:
// it rests a while longer.
struct EdgeDockCall {
    static constexpr ULONGLONG kDragMs = 600;

    ULONGLONG since = 0;
    int part = -1;
    bool pressed = false, blocked = false;

    bool Step(int at, bool button, ULONGLONG dwell, ULONGLONG now) // at: which one it calls, or -1 away from the edge
    {
        const bool press = button && !pressed;
        pressed = button;
        if (at < 0) {
            since = 0, part = -1, blocked = false;
            return false;
        }
        blocked = blocked || press;
        if (at != part)
            since = now, part = at;
        return !blocked && now - since >= (button ? std::max(dwell, kDragMs) : dwell);
    }
};

// Whether it stays: while it is in use, or the pointer is on it, and a moment longer than that.
struct EdgeDockStay {
    static constexpr ULONGLONG kLeaveMs = 350;

    ULONGLONG leftAt = 0;
    bool used = false;

    bool Step(bool inUse, bool pointerOn, ULONGLONG now)
    {
        if (inUse || pointerOn) {
            used = inUse;
            leftAt = 0;
            return true;
        }
        if (std::exchange(used, false))
            return false; // another window was clicked: gone at once
        leftAt = leftAt ? leftAt : now;
        return now - leftAt < kLeaveMs;
    }
};

// What the settings keep of an app: its program's file name (the same after an update into another folder), or its
// package's id; not which of its processes it is.
inline std::wstring EdgeDockEntry(std::wstring_view key)
{
    if (const size_t pid = key.rfind(L"#pid:"); pid != std::wstring_view::npos)
        key = key.substr(0, pid);
    if (const size_t slash = key.find_last_of(L"\\/"); slash != std::wstring_view::npos && key.ends_with(L".exe"))
        key = key.substr(slash + 1);
    return std::wstring(key);
}

} // namespace wuyou
