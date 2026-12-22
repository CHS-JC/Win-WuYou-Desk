#include "shell/shell_handover.h"

#include "log.h"
#include "settings.h"
#include "shell/shell_stand_in.h"
#include "win32_path.h"

#include <dwmapi.h>
#include <tlhelp32.h>
#include <winrt/base.h>

#include <algorithm>
#include <cwctype>
#include <format>
#include <vector>

namespace wuyou {

namespace {

constexpr DWORD kStepMs = 250;
constexpr UINT kExitCode = 1; // Task Manager's and taskkill's: Windows restarts a shell that ends otherwise
constexpr wchar_t kTurnMutex[] = L"Local\\WuYou.ExplorerHandover";
constexpr DWORD kTurnMs = 120000;

bool WaitReady(ShellWorld& world, DWORD patience)
{
    DWORD steady = 0;
    for (DWORD waited = 0;; waited += kStepMs) {
        steady = world.Ready() ? steady + kStepMs : 0;
        if (steady >= kExplorerSteadyMs)
            return true;
        if ((waited >= patience && !steady) || !world.Pause(kStepMs))
            return false;
    }
}

std::wstring ExplorerPath()
{
    wchar_t windows[MAX_PATH] = {};
    return GetWindowsDirectoryW(windows, MAX_PATH) ? std::wstring(windows) + L"\\explorer.exe" : std::wstring{};
}

// Windows' own, the 32-bit one too: it is anywhere below the Windows folder.
bool IsExplorer(DWORD pid)
{
    wchar_t windows[MAX_PATH] = {};
    const UINT n = GetWindowsDirectoryW(windows, MAX_PATH);
    const std::wstring path = pid ? ProcessImagePath(pid) : std::wstring{};
    const size_t name = path.find_last_of(L'\\');
    return n && name != std::wstring::npos && name >= n && _wcsnicmp(path.c_str(), windows, n) == 0 && _wcsicmp(path.c_str() + name + 1, L"explorer.exe") == 0;
}

DWORD ExplorerOf(HWND window)
{
    DWORD pid = 0;
    return window && GetWindowThreadProcessId(window, &pid) && IsExplorer(pid) ? pid : 0;
}

HWND ExplorerTaskbar(DWORD pid)
{
    for (HWND w = nullptr; (w = FindWindowExW(nullptr, w, L"Shell_TrayWnd", nullptr)) != nullptr;) {
        DWORD owner = 0;
        if (GetWindowThreadProcessId(w, &owner) && owner == pid)
            return w;
    }
    return nullptr;
}

// Empty: Windows does not say.
std::wstring CommandLineOf(HANDLE process)
{
    using Query = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
    static const auto kQuery = reinterpret_cast<Query>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess"));
    struct Text { // UNICODE_STRING, its characters after it
        USHORT bytes, room;
        const wchar_t* at;
    };
    constexpr ULONG kCommandLine = 60; // ProcessCommandLineInformation
    ULONG size = 0;
    if (!kQuery || (kQuery(process, kCommandLine, nullptr, 0, &size), size < sizeof(Text)))
        return {};
    std::vector<std::byte> buffer(size);
    if (kQuery(process, kCommandLine, buffer.data(), size, &size) < 0)
        return {};
    const auto* text = reinterpret_cast<const Text*>(buffer.data());
    return text->at ? std::wstring(text->at, text->bytes / sizeof(wchar_t)) : std::wstring{};
}

struct Process {
    DWORD pid, parent;
};

// Those of this name in this session, or all of it.
std::vector<Process> ProcessesHere(const wchar_t* name)
{
    std::vector<Process> found;
    DWORD own = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &own);
    const HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (all == INVALID_HANDLE_VALUE)
        return found;
    PROCESSENTRY32W p{sizeof(p)};
    for (BOOL ok = Process32FirstW(all, &p); ok; ok = Process32NextW(all, &p))
        if (DWORD session = 0; (!name || _wcsicmp(p.szExeFile, name) == 0) && ProcessIdToSessionId(p.th32ProcessID, &session) && session == own)
            found.push_back({p.th32ProcessID, p.th32ParentProcessID});
    CloseHandle(all);
    return found;
}

std::vector<DWORD> ShellExplorers()
{
    std::vector<DWORD> found;
    for (const Process& p : ProcessesHere(L"explorer.exe")) {
        if (!IsExplorer(p.pid))
            continue;
        const winrt::handle process{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, p.pid)};
        if (!process || WaitForSingleObject(process.get(), 0) == WAIT_OBJECT_0)
            continue;
        if (DWORD code = 0; GetExitCodeProcess(process.get(), &code) && code != STILL_ACTIVE)
            continue; // on its way out it no longer says what it was started with
        // One that cannot be told counts: a folder window less is better than a second shell beside the first.
        if (const std::wstring line = CommandLineOf(process.get()); line.empty() || IsShellCommandLine(line))
            found.push_back(p.pid);
    }
    // whatever it was started with, the one that has the desktop is the shell
    if (const DWORD shell = ExplorerPid(); shell && std::ranges::find(found, shell) == found.end())
        found.push_back(shell);
    return found;
}

// Ends them and waits until each is gone.
bool End(const std::vector<DWORD>& pids, DWORD patience)
{
    std::vector<winrt::handle> open;
    bool all = true;
    for (const DWORD pid : pids) {
        winrt::handle process{OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid)};
        if (!process) {
            all &= GetLastError() == ERROR_INVALID_PARAMETER; // gone already
            continue;
        }
        TerminateProcess(process.get(), kExitCode);
        open.push_back(std::move(process));
    }
    const ULONGLONG until = GetTickCount64() + patience;
    for (const winrt::handle& process : open) {
        const ULONGLONG now = GetTickCount64();
        all &= WaitForSingleObject(process.get(), now < until ? DWORD(until - now) : 0) == WAIT_OBJECT_0;
    }
    return all;
}

void EndStoreAppHosts()
{
    for (const wchar_t* name : {L"SystemSettings.exe", L"ApplicationFrameHost.exe"})
        EndProcessesNamed(name);
}

std::wstring SessionKey(const wchar_t* name)
{
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    return std::format(L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\SessionInfo\\{}\\{}", session, name);
}

constexpr wchar_t kOutKey[] = L"WuYouExplorerOut";

class RealShell final : public ShellWorld {
public:
    explicit RealShell(HANDLE stop) : stop_(stop) {}
    bool AnyExplorer() override { return ExplorerThere(); }
    bool EndExplorers(DWORD patience) override
    {
        const std::vector<DWORD> pids = ShellExplorers();
        const bool ok = End(pids, patience);
        Log(ok ? L"explorer: ended (%zu)" : L"explorer: %zu ended, but not all of them are gone", pids.size());
        return ok;
    }
    bool Ready() override
    {
        const DWORD pid = ExplorerPid();
        const HWND taskbar = pid ? ExplorerTaskbar(pid) : nullptr;
        DWORD_PTR answer = 0;
        return taskbar && SendMessageTimeoutW(taskbar, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 1000, &answer) &&
               SendMessageTimeoutW(GetShellWindow(), WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 1000, &answer);
    }
    void EndStandIns() override
    {
        EndOwnDesktop();
        if (ExplorerPid())
            return;
        for (const Process& p : ProcessesHere(L"ShellAppRuntime.exe"))
            if (!End({p.pid}, kStandInGoneMs))
                Log(L"stand-in: the Store apps' shell does not end");
    }
    bool StartExplorer() override
    {
        EndIdleStoreApps();
        // It would start the apps of the sign-in once more.
        MarkSession(L"RunStuffHasBeenRun"), MarkSession(L"StartupHasBeenRun");
        PROCESS_INFORMATION pi{};
        if (!StartWithUserEnvironment(ExplorerPath(), {}, 0, {}, pi)) {
            Log(L"explorer: could not be started again (%lu)", GetLastError());
            return false;
        }
        CloseHandle(pi.hThread), CloseHandle(pi.hProcess);
        Log(L"explorer: started again (%lu)", pi.dwProcessId);
        return true;
    }
    bool SigningOut() override { return GetSystemMetrics(SM_SHUTTINGDOWN) != 0; }
    bool Pause(DWORD ms) override { return WaitForSingleObject(stop_ ? stop_ : GetCurrentProcess(), ms) == WAIT_TIMEOUT; }

private:
    HANDLE stop_;
};

// Only one process at a time takes Explorer out or brings it back: two that start one would have two of them.
class Turn {
public:
    Turn() : mutex_(CreateMutexW(nullptr, FALSE, kTurnMutex))
    {
        const DWORD got = mutex_ ? WaitForSingleObject(mutex_, kTurnMs) : WAIT_FAILED;
        held_ = got == WAIT_OBJECT_0 || got == WAIT_ABANDONED;
    }
    ~Turn()
    {
        if (held_)
            ReleaseMutex(mutex_);
        if (mutex_)
            CloseHandle(mutex_);
    }
    Turn(const Turn&) = delete;
    Turn& operator=(const Turn&) = delete;
    explicit operator bool() const { return held_; }

private:
    HANDLE mutex_;
    bool held_ = false;
};

} // namespace

bool IsShellCommandLine(std::wstring_view line)
{
    const auto trim = [](std::wstring_view s) {
        while (!s.empty() && std::iswspace(s.front()))
            s.remove_prefix(1);
        while (!s.empty() && std::iswspace(s.back()))
            s.remove_suffix(1);
        return s;
    };
    line = trim(line);
    size_t end = 0;
    std::wstring_view program;
    if (line.starts_with(L'"')) {
        if ((end = line.find(L'"', 1)) == std::wstring_view::npos)
            return false;
        program = line.substr(1, end - 1);
        ++end;
    } else {
        end = std::min(line.find_first_of(L" \t"), line.size());
        program = line.substr(0, end);
    }
    constexpr std::wstring_view kName = L"explorer.exe";
    if (program.size() < kName.size() || _wcsnicmp(program.data() + program.size() - kName.size(), kName.data(), kName.size()) != 0)
        return false;
    for (std::wstring_view rest = trim(line.substr(end)); !rest.empty();) {
        const size_t stop = std::min(rest.find_first_of(L" \t"), rest.size());
        const std::wstring_view word = rest.substr(0, stop);
        if (word.size() < 2 || word.front() != L'/' || word.find_first_of(L",\\/:\"", 1) != std::wstring_view::npos)
            return false;
        rest = trim(rest.substr(stop));
    }
    return true;
}

bool GiveExplorerBack(ShellWorld& world)
{
    if (world.SigningOut())
        return true; // the next sign-in starts it
    world.EndStandIns();
    for (int i = 0; i < kExplorerStarts; ++i) {
        // Windows, Task Manager or a program may have started one: it gets its chance.
        if (world.AnyExplorer() && WaitReady(world, kExplorerOwnMs))
            return true;
        bool there = false;
        if (world.AnyExplorer()) {
            if (!world.EndExplorers(kExplorerEndMs))
                return false;
            for (DWORD waited = 0; !there && waited < kWindowsRestartMs; waited += kStepMs) {
                if (!world.Pause(kStepMs))
                    return false;
                there = world.AnyExplorer();
            }
        }
        if (world.SigningOut())
            return true;
        if (!there && !world.StartExplorer() && !world.Pause(kStepMs))
            return false;
        if (WaitReady(world, kExplorerStartMs))
            return true;
        if (!world.Pause(0))
            return false;
    }
    return false;
}

DWORD ExplorerPid() { return ExplorerOf(GetShellWindow()); }

bool ExplorerThere() { return !ShellExplorers().empty(); }

ULONGLONG ExplorerQuietMs(DWORD pid)
{
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    const auto ticks = [](const FILETIME& t) { return ULONGLONG(t.dwHighDateTime) << 32 | t.dwLowDateTime; };
    ULONGLONG quiet = ~0ULL;
    for (const Process& p : ProcessesHere(nullptr)) {
        if (p.parent != pid)
            continue;
        const winrt::handle process{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, p.pid)};
        FILETIME created{}, exited{}, kernel{}, user{};
        if (process && GetProcessTimes(process.get(), &created, &exited, &kernel, &user))
            quiet = std::min(quiet, ticks(now) > ticks(created) ? (ticks(now) - ticks(created)) / 10000 : 0);
    }
    return quiet;
}

std::vector<DWORD> ProcessesNamed(const wchar_t* name)
{
    std::vector<DWORD> pids;
    for (const Process& p : ProcessesHere(name))
        pids.push_back(p.pid);
    return pids;
}

void EndProcessesNamed(const wchar_t* name)
{
    if (const auto pids = ProcessesNamed(name); !pids.empty() && !End(pids, 1000))
        Log(L"stand-in: %s does not end", name);
}

void EndIdleStoreApps()
{
    if (!OpenStoreApp())
        EndStoreAppHosts();
}

bool MarkSession(const wchar_t* name)
{
    HKEY key = nullptr;
    const LSTATUS error = RegCreateKeyExW(HKEY_CURRENT_USER, SessionKey(name).c_str(), 0, nullptr, REG_OPTION_VOLATILE, KEY_READ, nullptr, &key, nullptr);
    if (key)
        RegCloseKey(key);
    return error == ERROR_SUCCESS;
}

bool NoteExplorerOut(bool out)
{
    if (out)
        return MarkSession(kOutKey);
    const LSTATUS error = RegDeleteKeyW(HKEY_CURRENT_USER, SessionKey(kOutKey).c_str());
    return error == ERROR_SUCCESS || error == ERROR_FILE_NOT_FOUND;
}

bool ExplorerNotedOut()
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, SessionKey(kOutKey).c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS)
        return false;
    RegCloseKey(key);
    return true;
}

bool EndExplorer()
{
    const Turn turn;
    // Looked for before: Explorer hides the windows of sleeping Store apps, and nobody does once it has gone.
    const bool idle = !OpenStoreApp();
    // Before it goes: a crash from here on is put right by the guard.
    if (!turn || !NoteExplorerOut(true))
        return false;
    const bool ended = RealShell(nullptr).EndExplorers(kExplorerEndMs);
    if (idle)
        EndStoreAppHosts();
    return ended;
}

bool ReturnExplorer(HANDLE stop)
{
    const Turn turn;
    if (!turn)
        return false;
    RealShell shell(stop);
    if (!GiveExplorerBack(shell)) {
        Log(L"explorer: not back as the shell yet");
        return false;
    }
    if (!NoteExplorerOut(false))
        Log(L"explorer: the note that it is out stays; it is forgotten at the sign-out");
    Log(L"explorer: it is the shell again");
    return true;
}

void StartExplorerIfLeftOut()
{
    if (const std::wstring dir = DataDirectory(); !dir.empty())
        DeleteFileW((dir + L"\\explorer.off").c_str()); // the note of an earlier version; it outlived the sign-out
    if (!ExplorerNotedOut())
        return;
    Log(L"explorer: left out by a run of WuYou that did not end as it should");
    ReturnExplorer();
}

} // namespace wuyou
