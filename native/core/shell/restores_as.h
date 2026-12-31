// How a minimized window comes back. Windows keeps to itself whether it was maximized before (WPF_RESTORETOMAXIMIZED), and a
// placement given without that flag does not reliably take it back: a window put away maximized, and then given its place
// among others, came back over all of them. Those that were given such a place are remembered here. For any thread.
#pragma once

#include <windows.h>

#include <mutex>
#include <unordered_set>

namespace wuyou::restores {

namespace detail {
inline std::mutex g_lock;
inline std::unordered_set<HWND> g_ordinary;
} // namespace detail

// It has been given a place as an ordinary window while it is minimized; false: it comes back as Windows has it.
inline void AsOrdinary(HWND window, bool on)
{
    std::lock_guard lock(detail::g_lock);
    if (on)
        detail::g_ordinary.insert(window);
    else
        detail::g_ordinary.erase(window);
}

inline bool Ordinary(HWND window)
{
    std::lock_guard lock(detail::g_lock);
    return detail::g_ordinary.contains(window);
}

// Up again, or gone: what comes now is as Windows has it.
inline void Forget()
{
    std::lock_guard lock(detail::g_lock);
    std::erase_if(detail::g_ordinary, [](HWND h) { return !IsWindow(h) || !IsIconic(h); });
}

// It is minimized, and comes back maximized.
inline bool Maximized(HWND window, const WINDOWPLACEMENT& wp) { return (wp.flags & WPF_RESTORETOMAXIMIZED) && IsIconic(window) && !Ordinary(window); }

} // namespace wuyou::restores
