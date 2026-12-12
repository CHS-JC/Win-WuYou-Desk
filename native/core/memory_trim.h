// Atrium's memory while no one uses it. Each of its processes (the host, the desktop agent, the guard)
// gives Windows the pages it has not touched lately once input has rested kTrimIdleMs, once for each
// such rest: what it touches next comes back from memory (Windows' standby list), not from the disk,
// unless Windows needed the room meanwhile. And when Windows runs short, it takes Atrium's pages before
// those of the apps in use (a lower memory priority): a shell waits in the background most of the time.
#pragma once

#include <windows.h>

namespace atrium {

inline constexpr DWORD kTrimIdleMs = 30000;

inline void LowerMemoryPriority()
{
    MEMORY_PRIORITY_INFORMATION info{};
    info.MemoryPriority = MEMORY_PRIORITY_BELOW_NORMAL;
    SetProcessInformation(GetCurrentProcess(), ProcessMemoryPriority, &info, sizeof(info));
}

// Input has rested kTrimIdleMs, and not yet for this rest: `trimmed` keeps the last input it was for.
inline bool RestedForTrim(DWORD& trimmed)
{
    LASTINPUTINFO input{};
    input.cbSize = sizeof(input);
    if (!GetLastInputInfo(&input) || input.dwTime == trimmed || GetTickCount() - input.dwTime < kTrimIdleMs)
        return false;
    trimmed = input.dwTime;
    return true;
}

inline void TrimWorkingSet() { SetProcessWorkingSetSizeEx(GetCurrentProcess(), SIZE_T(-1), SIZE_T(-1), 0); }

} // namespace atrium
