// The margin the taskbar keeps free round the windows while it stays in view (bar_air.h): they float, with the same
// room on every side. It is part of the work area, so that maximized windows keep to it; what belongs to the screen's
// edge itself (Stage Manager's strip, a docked window, the widgets) leaves it out of account.
#pragma once

#include <windows.h>

#include <algorithm>
#include <mutex>
#include <unordered_map>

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

} // namespace screen_air

} // namespace wuyou
