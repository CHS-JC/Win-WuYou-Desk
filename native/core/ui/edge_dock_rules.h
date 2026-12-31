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

// What is kept of an app: how large it is docked, and where its window was as an ordinary one.
struct EdgeDockKept {
    EdgeDockSize size;
    RECT before{};
};

// A docked window is closed: there is none any more, or its app has hidden it (in the tray), which counts once it stays so;
// some hide their window for a moment as they change it.
inline constexpr ULONGLONG kEdgeDockClosedMs = 400;
inline bool EdgeDockGone(bool window, bool visible, ULONGLONG unseenAt, ULONGLONG now)
{
    return !window || (!visible && unseenAt && now - unseenAt >= kEdgeDockClosedMs);
}

// Apps open their window where they had it as it was closed. Is this the place it had docked? Then it is not its own: it
// gets the one from before.
inline bool EdgeDockLeftover(const RECT& is, const EdgeDockKept& kept)
{
    const LONG w = is.right - is.left, h = is.bottom - is.top;
    return !IsRectEmpty(&kept.before) && std::abs(w - kept.size.width) <= 4 && std::abs(h - kept.size.height) <= 4 &&
           (std::abs(kept.before.right - kept.before.left - w) > 4 || std::abs(kept.before.bottom - kept.before.top - h) > 4);
}

// At first as high as there is room and as wide as it was, though no wider than a chat needs.
inline EdgeDockSize EdgeDockFirstSize(const RECT& was, const RECT& free, float scale)
{
    const LONG gap = std::lround(kEdgeDockGap * scale), room = free.right - free.left;
    const LONG least = std::min<LONG>(std::lround(360 * scale), room), most = std::max<LONG>(std::min<LONG>(std::lround(760 * scale), room / 2), least);
    return {std::clamp<LONG>(was.right - was.left, least, most), free.bottom - free.top - 2 * gap, gap};
}

// Several docked at one edge: their icons beside the one that is out (ui/edge_dock_tabs.h), DIP: one each `kEdgeDockTab`,
// from the top.
inline constexpr float kEdgeDockTabs = 56, kEdgeDockTab = 48, kEdgeDockTabsPad = 6;

// Its frame while it is seen: at that side of the free area, inside it whatever its size. tabs: the icons of several
// have their place beside it, however wide it is.
inline RECT EdgeDockOut(const EdgeDockSize& size, const RECT& free, bool right, float scale, bool tabs = false)
{
    const LONG gap = std::lround(kEdgeDockGap * scale), beside = tabs ? std::lround(kEdgeDockTabs * scale) + gap : 0;
    const LONG width = std::max<LONG>(1, std::min(size.width, free.right - free.left - 2 * gap - beside)),
               height = std::min(size.height, free.bottom - free.top - 2 * gap);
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
// Below the work area, down to the corner, it does as well, if no bar is under the pointer there (`bar`).
inline bool EdgeDockCalls(LONG y, const RECT& work, float scale, bool bar = true)
{
    return y >= work.top + std::lround(56 * scale) && (y < work.bottom || !bar);
}

// The pointer rests at the edge (0), beside it (1: it counts too, after a longer rest), or not (-1). A maximized window has
// its scroll bar there; whoever is on that moves or presses.
inline constexpr float kEdgeDockBeside = 14; // DIP
inline int EdgeDockRests(LONG x, const RECT& screen, bool right, bool seam, float scale)
{
    const LONG away = right ? screen.right - 1 - x : x - screen.left;
    if (away < 0)
        return -1;
    if (away <= (seam ? std::max<LONG>(1, std::lround(3 * scale) - 1) : 1))
        return 0;
    return !seam && away < std::lround(kEdgeDockBeside * scale) ? 1 : -1;
}

// They glide along as the window beside them gets wider or narrower: a step of the way each time they are looked at. Never
// over the window meanwhile: one that is wider already has them beside it at once.
inline RECT EdgeDockTabsStep(const RECT& at, const RECT& to, const RECT& out)
{
    RECT hit{};
    if (at.top != to.top || at.bottom != to.bottom || at.right - at.left != to.right - to.left || IntersectRect(&hit, &at, &out))
        return to;
    const LONG way = to.left - at.left, step = LONG(std::lround(float(way) * 0.3f));
    if (std::abs(way) <= 2 || step == 0)
        return to;
    RECT next = at;
    OffsetRect(&next, step, 0);
    return next;
}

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

// Where the icons are beside the frame of the one that is out. Empty: it leaves no room for them (an app that does not get
// any narrower), and they are never over it.
inline RECT EdgeDockTabsAt(const RECT& out, const RECT& free, int count, bool right, float scale)
{
    const LONG gap = std::lround(kEdgeDockGap * scale), w = std::lround(kEdgeDockTabs * scale);
    const LONG h = std::min<LONG>(std::lround((kEdgeDockTab * float(count) + 2 * kEdgeDockTabsPad) * scale), free.bottom - free.top);
    const LONG left = right ? out.left - gap - w : out.right + gap;
    if (left < free.left || left + w > free.right)
        return RECT{};
    const LONG top = std::clamp((out.top + out.bottom - h) / 2, free.top, free.bottom - h);
    return RECT{left, top, left + w, top + h};
}

// How high each of them is, DIP, in `height` px for all: less where there are more than fit, so that none is out of reach.
inline float EdgeDockTabStep(int count, LONG height, float scale)
{
    return std::min(kEdgeDockTab, (float(height) / scale - 2 * kEdgeDockTabsPad) / float(std::max(count, 1)));
}

// Dragged by its title bar: how much of the way that undocks it is made, 1: let go now, it is undocked (`elsewhere`: on
// another screen).
inline constexpr float kEdgeDockLeave = 96; // DIP from the edge
inline float EdgeDockLeaves(const RECT& is, const RECT& free, bool right, bool elsewhere, float scale)
{
    const float from = float(right ? free.right - is.right : is.left - free.left) / scale - kEdgeDockGap;
    return elsewhere ? 1.f : std::clamp(from / (kEdgeDockLeave - kEdgeDockGap), 0.f, 1.f);
}

// And with the pointer there it goes beside the windows on the stage; in the middle of the screen it takes the stage alone.
inline bool EdgeDockJoins(LONG x, const RECT& free)
{
    const LONG third = (free.right - free.left) / 3;
    return x < free.left + third || x >= free.right - third;
}

// Its title bar, where it is taken hold of; not the caption buttons at its end.
inline bool EdgeDockTitle(POINT p, const RECT& frame, float scale)
{
    const LONG buttons = std::min<LONG>(std::lround(146 * scale), (frame.right - frame.left) / 2);
    return p.y >= frame.top && p.y < frame.top + std::lround(38 * scale) && p.x >= frame.left && p.x < frame.right - buttons;
}

// What says so (ui/edge_dock_handle.h): beside the title bar, towards the middle of the screen, or on the other side where
// there is no room. Empty: on neither.
inline constexpr float kEdgeDockHandleWidth = 248, kEdgeDockHandleHeight = 34; // DIP; as wide as the longest text needs
inline RECT EdgeDockHandleAt(const RECT& frame, const RECT& free, bool right, float scale)
{
    const LONG gap = std::lround(kEdgeDockGap * scale), w = std::lround(kEdgeDockHandleWidth * scale), h = std::lround(kEdgeDockHandleHeight * scale);
    const LONG top = std::clamp<LONG>(frame.top + std::lround(4 * scale), free.top, std::max(free.top, free.bottom - h));
    const LONG before = frame.left - gap - w, after = frame.right + gap;
    for (const LONG left : {right ? before : after, right ? after : before})
        if (left >= free.left && left + w <= free.right)
            return RECT{left, top, left + w, top + h};
    return RECT{};
}

inline int EdgeDockTabAt(LONG y, int count, LONG height, float scale) // y: px from their top
{
    const float at = (float(y) / scale - kEdgeDockTabsPad) / std::max(1.f, EdgeDockTabStep(count, height, scale));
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

// One that is away got the keys. Called for: its app wants to be seen, or Alt+Tab picked it. Or only passed on to it: the
// window that had them went (closed, minimized, on its way into the strip), and Windows gave them to the next one, seen or
// not. Such a one stays where it is.
struct EdgeDockKeys {
    bool gone = false;     // the window that had the keys before is not there any more
    bool wentNow = false;  // or one that had them a moment ago
    bool ownDialog = false; // it was a dialog or a menu of the same app
    bool ours = false;     // it was a popup of WuYou's: a menu, the start menu
    bool others = false;   // an ordinary window is there still: Windows would have given them to that
    bool let = false;      // a click in the tray, on a notice or an app's icon let it come forward
    bool switcher = false; // it was Windows' own Alt+Tab
};
inline bool EdgeDockPassed(const EdgeDockKeys& k)
{
    if (k.ownDialog || k.switcher)
        return false;
    if (k.ours)
        return !k.others && !k.let;
    return k.gone || k.wentNow;
}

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
