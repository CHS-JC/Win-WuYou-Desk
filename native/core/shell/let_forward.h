// The user's click lets another program come to the front (a tray icon, a notice, something started). Said to Windows, and
// remembered: a window docked at the screen's edge that gets the keys then was called for (ui/edge_dock.h).
#pragma once

#include <windows.h>

#include <atomic>

namespace wuyou {

inline std::atomic<ULONGLONG> g_letForwardAt{0};

inline BOOL LetForward(DWORD pid)
{
    g_letForwardAt.store(GetTickCount64(), std::memory_order_relaxed);
    return AllowSetForegroundWindow(pid);
}

inline bool LetForwardWithin(ULONGLONG ms)
{
    const ULONGLONG at = g_letForwardAt.load(std::memory_order_relaxed);
    return at != 0 && GetTickCount64() - at < ms;
}

} // namespace wuyou
