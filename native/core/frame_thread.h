// The threads an animation hangs on. WuYou is hardly ever the foreground program, so Windows may give its threads the slow
// cores or a low clock, and an app that lays itself out anew beside an animation (a browser made larger) goes before them:
// a frame late by a few ms is one that is seen to stutter. They ask for the fast cores, and go first for the little they do.
#pragma once

#include <windows.h>

namespace wuyou {

inline void FastCores(HANDLE thread)
{
    THREAD_POWER_THROTTLING_STATE state{};
    state.Version = THREAD_POWER_THROTTLING_CURRENT_VERSION;
    state.ControlMask = THREAD_POWER_THROTTLING_EXECUTION_SPEED;
    state.StateMask = 0; // never slowed down
    SetThreadInformation(thread, ThreadPowerThrottling, &state, sizeof(state));
}

// This thread does nothing but move something frame by frame.
inline void FrameThread()
{
    FastCores(GetCurrentThread());
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
}

} // namespace wuyou
