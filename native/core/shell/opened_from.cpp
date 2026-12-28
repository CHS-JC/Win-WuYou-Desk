#include "shell/opened_from.h"

#include "shell/task_model.h"
#include "win32_path.h"

#include <tlhelp32.h>

#include <algorithm>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace wuyou {

namespace {

constexpr int kGenerations = 6;
constexpr size_t kKnownMost = 64;

DWORD ProcessOf(HWND h)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    return pid;
}

// 0: not to be told.
ULONGLONG StartOf(DWORD pid)
{
    const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process)
        return 0;
    FILETIME start{}, end{}, kernel{}, user{};
    const bool ok = GetProcessTimes(process, &start, &end, &kernel, &user) != FALSE;
    CloseHandle(process);
    return ok ? (ULONGLONG(start.dwHighDateTime) << 32) | start.dwLowDateTime : 0;
}

struct Process {
    DWORD pid = 0;
    ULONGLONG start = 0;
    bool operator==(const Process&) const = default;
};

std::unordered_map<DWORD, DWORD> Parents()
{
    std::unordered_map<DWORD, DWORD> parents;
    const HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (all == INVALID_HANDLE_VALUE)
        return parents;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(all, &entry); more; more = Process32NextW(all, &entry))
        parents[entry.th32ProcessID] = entry.th32ParentProcessID;
    CloseHandle(all);
    return parents;
}

// The programs that have started this one, the nearest first. That does not change: found out once for each.
// Only for the thread the stage and the docked windows live on.
const std::vector<Process>& StartedBy(const Process& process)
{
    static std::unordered_map<DWORD, std::pair<ULONGLONG, std::vector<Process>>> known;
    if (const auto it = known.find(process.pid); it != known.end() && it->second.first == process.start)
        return it->second.second;
    if (known.size() >= kKnownMost)
        known.clear();
    const std::unordered_map<DWORD, DWORD> parents = Parents();
    std::vector<Process> chain;
    for (Process at = process; int(chain.size()) < kGenerations;) {
        const auto up = parents.find(at.pid);
        if (up == parents.end() || !up->second || up->second == at.pid)
            break;
        const Process parent{up->second, StartOf(up->second)};
        if (!parent.start || parent.start > at.start)
            break; // it has ended, and another one has its number by now
        chain.push_back(at = parent);
    }
    return (known[process.pid] = {process.start, std::move(chain)}).second;
}

} // namespace

bool SameMaker(std::wstring_view one, std::wstring_view other)
{
    if (one.empty() || one.size() != other.size() || !std::ranges::equal(one, other, [](wchar_t a, wchar_t b) { return towlower(a) == towlower(b); }))
        return false;
    std::wstring low(one);
    std::ranges::transform(low, low.begin(), [](wchar_t c) { return wchar_t(towlower(c)); });
    return low.find(L"microsoft") == std::wstring::npos;
}

bool SameProgramWindow(HWND one, HWND other)
{
    const DWORD a = ProcessOf(one), b = ProcessOf(other);
    return a && b && (a == b || SameExecutableWindow(one, ProcessImagePath(b)));
}

HWND OpenedFrom(HWND window, std::span<const HWND> windows)
{
    Process mine{ProcessOf(window)};
    if (!mine.pid || windows.empty() || !(mine.start = StartOf(mine.pid)))
        return nullptr;
    for (const Process& process : StartedBy(mine)) {
        const auto from = std::ranges::find_if(windows, [&](HWND h) { return ProcessOf(h) == process.pid; });
        if (from == windows.end() || StartOf(process.pid) != process.start)
            continue;
        const auto maker = [](DWORD pid) { return detail::TaskFileText(ProcessImagePath(pid), L"CompanyName"); };
        return SameMaker(maker(mine.pid), maker(process.pid)) ? *from : nullptr;
    }
    return nullptr;
}

} // namespace wuyou
