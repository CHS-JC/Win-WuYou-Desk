#include "resource_watch.h"

#include "log.h"
#include "performance.h"

#include <psapi.h>
#include <tlhelp32.h>
#include <winrt/base.h>

namespace wuyou {

namespace {

size_t Threads()
{
    const winrt::file_handle all{CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)};
    if (!all)
        return 0;
    PROCESSENTRY32W p{};
    p.dwSize = sizeof(p);
    for (BOOL ok = Process32FirstW(all.get(), &p); ok; ok = Process32NextW(all.get(), &p))
        if (p.th32ProcessID == GetCurrentProcessId())
            return p.cntThreads;
    return 0;
}

} // namespace

void ResourceWatch::Look(ULONGLONG now, size_t cardMb)
{
    if (!Due(now))
        return;
    const double cpu = ProcessCpuMs(), over = lookedAt_ ? double(now - lookedAt_) : 0;
    PROCESS_MEMORY_COUNTERS_EX memory{};
    memory.cb = sizeof(memory);
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory));
    DWORD handles = 0;
    GetProcessHandleCount(GetCurrentProcess(), &handles);
    const std::array<size_t, 5> is{memory.PrivateUsage >> 20, handles, GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS),
                                   GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS), Threads()};
    Log(L"resources: %zu MB (%zu MB in use now), %zu MB on the graphics card, %zu handles, %zu GDI, %zu USER, %zu threads, %.2f%% of one core", is[0],
        size_t(memory.WorkingSetSize >> 20), cardMb, is[1], is[2], is[3], is[4], over > 0 ? 100 * (cpu - cpuMs_) / over : 0.0);
    static constexpr std::array<const wchar_t*, 5> kNames{L"memory (MB)", L"handles", L"GDI objects", L"USER objects", L"threads"};
    for (size_t i = 0; i < is.size(); ++i)
        if (const auto grown = grows_[i].Look(is[i]))
            Log(L"resources: %s only grew for an hour, by %zu to %zu: a leak?", kNames[i], *grown, is[i]);
    lookedAt_ = now;
    cpuMs_ = cpu;
}

} // namespace wuyou
