// The margin the taskbar keeps free round the windows while it stays in view (bar_air.h): they float, with the same
// room on every side. It is part of the work area, so that maximized windows keep to it; what belongs to the screen's
// edge itself (Work&Flow's strip, a docked window, the widgets) leaves it out of account.
#pragma once

#include <windows.h>

#include <algorithm>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace wuyou {

inline constexpr float kScreenAir = 12; // DIP, as between windows laid out beside each other

namespace screen_air {

struct Kept {
    std::mutex lock;
    std::unordered_map<HMONITOR, RECT> insets;
};

inline Kept& All()
{
    static Kept kept;
    return kept;
}

// px on each side of it; all 0: none.
inline void Set(HMONITOR monitor, const RECT& insets)
{
    Kept& kept = All();
    std::lock_guard lock(kept.lock);
    if (insets.left | insets.top | insets.right | insets.bottom)
        kept.insets[monitor] = insets;
    else
        kept.insets.erase(monitor);
}

inline RECT Outer(const RECT& work, const RECT& air, const RECT& screen)
{
    return RECT{std::max(screen.left, work.left - air.left), std::max(screen.top, work.top - air.top), std::min(screen.right, work.right + air.right),
                std::min(screen.bottom, work.bottom + air.bottom)};
}

// The work area as it would be without the margin.
inline RECT Without(HMONITOR monitor, const RECT& work, const RECT& screen)
{
    Kept& kept = All();
    std::lock_guard lock(kept.lock);
    const auto it = kept.insets.find(monitor);
    return it != kept.insets.end() ? Outer(work, it->second, screen) : work;
}

inline RECT Inner(const RECT& work, const RECT& strips)
{
    const RECT in{work.left + strips.left, work.top + strips.top, work.right - strips.right, work.bottom - strips.bottom};
    return in.left < in.right && in.top < in.bottom ? in : work;
}

// The work area a screen is about to have, known before Windows does: the windows set off for it at once. Explorer, where
// it counts the strips, gives it in steps (the first right away, the others up to a second later), and they went along with
// each of them, one after the other.
inline constexpr ULONGLONG kAheadMs = 2000;

struct Coming {
    std::mutex lock;
    std::unordered_map<HMONITOR, std::pair<RECT, ULONGLONG>> areas; // until when it is taken for granted
};

inline Coming& AllComing()
{
    static Coming coming;
    return coming;
}

inline void Tell(HMONITOR monitor, const RECT& work, ULONGLONG now)
{
    Coming& coming = AllComing();
    std::lock_guard lock(coming.lock);
    coming.areas[monitor] = {work, now + kAheadMs};
}

inline void Forget(HMONITOR monitor)
{
    Coming& coming = AllComing();
    std::lock_guard lock(coming.lock);
    coming.areas.erase(monitor);
}

// `work`: as Windows has it.
inline RECT Ahead(HMONITOR monitor, const RECT& work, ULONGLONG now)
{
    Coming& coming = AllComing();
    std::lock_guard lock(coming.lock);
    const auto it = coming.areas.find(monitor);
    if (it == coming.areas.end())
        return work;
    if (now < it->second.second)
        return it->second.first;
    coming.areas.erase(it);
    return work;
}

// The same, only if one is known to come, or came a moment ago.
inline bool Known(HMONITOR monitor, ULONGLONG now, RECT& work)
{
    work = Ahead(monitor, RECT{}, now);
    return !IsRectEmpty(&work);
}

} // namespace screen_air

} // namespace wuyou
