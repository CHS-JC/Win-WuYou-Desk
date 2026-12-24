// What WuYou may cost (setting `performance`): sparing | balanced | effects. Balanced goes by the PC: everything where it
// is plugged in, sparing on battery or with Windows' energy saver on.
//
// Sparing costs no effect: an animation takes as long and looks the same, in 60 frames a second instead of a screen's 120
// or 240, without raising the screen's rate for it, and fewer pictures of windows are kept. What draws is the same either
// way: the graphics card the screen hangs on (Gpu::ForMonitor). On a laptop that is the one in the processor, and the
// large one sleeps on; the processor itself would need more power for the same pictures, not less.
#pragma once

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <string_view>

namespace wuyou {

enum class PerformanceLevel { Sparing, Balanced, Effects };

inline PerformanceLevel PerformanceLevelOf(std::wstring_view name)
{
    return name == L"sparing" ? PerformanceLevel::Sparing : name == L"effects" ? PerformanceLevel::Effects : PerformanceLevel::Balanced;
}

struct PowerNow {
    bool battery = true, unplugged = false, saver = false; // it has one; it runs on it; Windows saves energy
};

inline PowerNow ReadPower()
{
    SYSTEM_POWER_STATUS s{};
    if (!GetSystemPowerStatus(&s))
        return {};
    return {s.BatteryFlag != 128 && s.BatteryFlag != 255, s.ACLineStatus == 0, (s.SystemStatusFlag & 1) != 0}; // 128: none, 255: unknown
}

struct Performance {
    bool lean = false;  // fewer frames, less kept
    bool sharp = false; // pictures of windows in the background whole, at the screen's resolution
    bool saver = false;
    bool operator==(const Performance&) const = default;
};

inline Performance PerformanceFor(PerformanceLevel level, const PowerNow& power)
{
    switch (level) {
    case PerformanceLevel::Sparing: return {true, false, power.saver};
    case PerformanceLevel::Effects: return {false, true, false};
    default: return {power.unplugged || power.saver, !power.battery, power.saver};
    }
}

// Of the screen's frames, every how many-th is drawn: 60 a second or a few more, evenly.
inline int LeanFrameStep(double rate) { return std::max(1, int(rate / 60 + 0.05)); }

// A PC that cannot draw every frame of its screen draws every second one, evenly: that is smooth, one here and there left
// out is not. Told of each animation as it ends; asks itself for every frame again after a while.
struct FramePace {
    static constexpr double kLate = 0.72, kLeastRate = 48, kAgainMs = 600'000;
    int step = 1, late = 0;
    double since = 0;

    void Ended(int frames, double ms, double rate, int drawnStep, double now)
    {
        if (step > 1 && now - since > kAgainMs)
            --step, late = 0, since = now;
        if (frames < 12 || ms <= 0 || rate <= 0)
            return;
        late = 1000 * frames / ms < kLate * rate / std::max(drawnStep, 1) ? late + 1 : 0;
        if (late >= 3 && rate / (step + 1) >= kLeastRate)
            ++step, late = 0, since = now;
    }
};

// As they are now, for every thread.
inline std::atomic<bool> g_lean{false}, g_energySaver{false};
inline std::atomic<int> g_paceStep{1};

inline bool Lean() { return g_lean.load(std::memory_order_relaxed); }
inline int FrameStep(double rate) { return std::max(g_paceStep.load(std::memory_order_relaxed), Lean() ? LeanFrameStep(rate) : 1); }

// The processor's time WuYou has taken so far (ms, of all its cores together).
inline double ProcessCpuMs()
{
    FILETIME made{}, ended{}, kernel{}, user{};
    if (!GetProcessTimes(GetCurrentProcess(), &made, &ended, &kernel, &user))
        return 0;
    const auto ms = [](const FILETIME& t) { return double(ULONGLONG(t.dwHighDateTime) << 32 | t.dwLowDateTime) / 10'000; };
    return ms(kernel) + ms(user);
}

// How long ago the user last touched anything (ms).
inline DWORD InputRest()
{
    LASTINPUTINFO input{sizeof(input), 0};
    return GetLastInputInfo(&input) ? GetTickCount() - input.dwTime : 0;
}

} // namespace wuyou
