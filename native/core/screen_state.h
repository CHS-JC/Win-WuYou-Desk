// Whether anyone can see this session's screen. Off (Windows turned the display off for this session)
// or locked, nothing Atrium draws or watches is seen: the render threads stop drawing and polling the
// screen, and the watches look seldom, until it is back. Set on the host window from Windows'
// notifications (GUID_SESSION_DISPLAY_STATUS, WM_WTSSESSION_CHANGE).
//
// Input since the screen went to sleep counts as awake whatever a notification said or did not say: a
// notification that comes late, or not at all, never leaves a Dock standing still in front of the user.
// (Not in its first second: the keys of Win+L come up after the session has locked.)
#pragma once

#include <windows.h>

#include <atomic>

namespace atrium {

inline std::atomic<bool> g_displayOff{false}, g_sessionLocked{false};
inline std::atomic<DWORD> g_screenSleptAt{0}; // GetTickCount when it last went to sleep

inline void NoteScreenSleep(std::atomic<bool>& flag, bool on)
{
    if (on && !flag.load(std::memory_order_relaxed))
        g_screenSleptAt.store(GetTickCount(), std::memory_order_relaxed);
    flag.store(on, std::memory_order_relaxed);
}

inline bool ScreenAsleep()
{
    if (!g_displayOff.load(std::memory_order_relaxed) && !g_sessionLocked.load(std::memory_order_relaxed))
        return false;
    LASTINPUTINFO input{};
    input.cbSize = sizeof(input);
    return GetLastInputInfo(&input) && LONG(input.dwTime - g_screenSleptAt.load(std::memory_order_relaxed)) <= 1000;
}

} // namespace atrium
