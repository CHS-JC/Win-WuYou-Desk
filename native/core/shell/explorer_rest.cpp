#include "shell/explorer_rest.h"

#include "log.h"
#include "settings.h"
#include "shell/process_integrity.h"
#include "shell/shell_taskbar.h"
#include "win32_path.h"

#include <psapi.h>
#include <restartmanager.h>
#include <userenv.h>
#include <winrt/base.h>

namespace wuyou {

namespace {

constexpr DWORD kCloseMs = 15000; // to be gone, once the Restart Manager has asked
constexpr DWORD kNoSession = ~0u;
constexpr DWORD kStayMs = 3000;   // and to stay away: Windows starts its shell again if that ends in an error

DWORD ExplorerPid()
{
    DWORD pid = 0;
    if (HWND desktop = GetShellWindow())
        GetWindowThreadProcessId(desktop, &pid);
    return pid;
}

std::wstring ExplorerPath()
{
    wchar_t windows[MAX_PATH] = {};
    return GetWindowsDirectoryW(windows, MAX_PATH) ? std::wstring(windows) + L"\\explorer.exe" : std::wstring{};
}

// The shell is Explorer: a replacement (another shell the user chose) is none of WuYou's business.
bool ShellIsExplorer(DWORD pid) { return pid && _wcsicmp(ProcessImagePath(pid).c_str(), ExplorerPath().c_str()) == 0; }

std::wstring MarkPath()
{
    const std::wstring dir = DataDirectory();
    return dir.empty() ? std::wstring{} : dir + L"\\explorer.off";
}

void SetMemoryPriority(HANDLE process, ULONG priority)
{
    MEMORY_PRIORITY_INFORMATION info{};
    info.MemoryPriority = priority;
    SetProcessInformation(process, ProcessMemoryPriority, &info, sizeof(info));
}

// Folders the user has open, or a copy or a question under way: they are Explorer's, and would close with it.
bool HasOpenWindows(DWORD pid)
{
    struct Search {
        DWORD pid;
        bool found = false;
    } search{pid};
    EnumWindows(
        [](HWND h, LPARAM l) -> BOOL {
            auto* s = reinterpret_cast<Search*>(l);
            DWORD owner = 0;
            wchar_t cls[32] = {};
            if (!IsWindowVisible(h) || !GetWindowThreadProcessId(h, &owner) || owner != s->pid || !GetClassNameW(h, cls, 32))
                return TRUE;
            s->found = !wcscmp(cls, L"CabinetWClass") || !wcscmp(cls, L"OperationStatusWindow") || !wcscmp(cls, L"#32770");
            return !s->found;
        },
        reinterpret_cast<LPARAM>(&search));
    return search.found;
}

DWORD AskToClose(DWORD pid, HANDLE process, std::atomic<DWORD>& running)
{
    RM_UNIQUE_PROCESS shell{};
    shell.dwProcessId = pid;
    FILETIME exited{}, kernel{}, user{};
    if (!GetProcessTimes(process, &shell.ProcessStartTime, &exited, &kernel, &user))
        return GetLastError();
    DWORD session = 0;
    wchar_t key[CCH_RM_SESSION_KEY + 1] = {};
    if (const DWORD error = RmStartSession(&session, 0, key))
        return error;
    DWORD error = RmRegisterResources(session, 0, nullptr, 1, &shell, 0, nullptr);
    if (!error) {
        running = session;
        error = RmShutdown(session, 0, nullptr); // asked, never forced
        running = kNoSession;
    }
    RmEndSession(session);
    return error;
}

bool CloseExplorer(HANDLE stop, std::atomic<DWORD>& running)
{
    const DWORD pid = ExplorerPid();
    if (!ShellIsExplorer(pid)) {
        Log(L"explorer: the shell is not Explorer; left alone");
        return false;
    }
    const winrt::handle process{OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)};
    if (!process)
        return false;
    // Before asking: a crash from here on is put right by the guard.
    if (const std::wstring mark = MarkPath(); mark.empty() || !WriteTextFile(mark, std::to_wstring(pid)))
        return false;
    const DWORD error = AskToClose(pid, process.get(), running);
    const HANDLE ends[] = {process.get(), stop};
    if (WaitForMultipleObjects(2, ends, FALSE, error ? 0 : kCloseMs) != WAIT_OBJECT_0) {
        Log(L"explorer: it did not close when asked (%lu)", error);
        return false; // the mark stays: it may have closed when WuYou looks again (StartExplorerIfLeftOut)
    }
    for (DWORD waited = 0; waited < kStayMs; waited += 250) {
        if (GetShellWindow()) {
            Log(L"explorer: Windows started it again at once");
            return false;
        }
        if (WaitForSingleObject(stop, 250) == WAIT_OBJECT_0)
            break;
    }
    return true;
}

} // namespace

void StartExplorerIfLeftOut(DWORD patience)
{
    const std::wstring mark = MarkPath();
    if (mark.empty() || GetFileAttributesW(mark.c_str()) == INVALID_FILE_ATTRIBUTES)
        return;
    if (GetSystemMetrics(SM_SHUTTINGDOWN))
        return; // the next sign-in starts it
    // Asked a moment ago, it may be on its way out: the process the mark names is given time to be gone.
    if (const DWORD pid = ExplorerPid()) {
        const winrt::handle process{OpenProcess(SYNCHRONIZE, FALSE, pid)};
        if (ReadTextFile(mark) != std::to_wstring(pid) || !process || WaitForSingleObject(process.get(), patience) != WAIT_OBJECT_0) {
            DeleteFileW(mark.c_str());
            return;
        }
    }
    DeleteFileW(mark.c_str());
    const std::wstring path = ExplorerPath();
    // The user's own environment, not WuYou's: every app started from the desktop later inherits it.
    winrt::handle token;
    void* environment = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY | TOKEN_DUPLICATE, token.put()))
        CreateEnvironmentBlock(&environment, token.get(), FALSE);
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    const BOOL started = CreateProcessW(path.c_str(), nullptr, nullptr, nullptr, FALSE, CREATE_UNICODE_ENVIRONMENT, environment, nullptr, &si, &pi);
    const DWORD error = started ? 0 : GetLastError();
    if (environment)
        DestroyEnvironmentBlock(environment);
    if (!started) {
        Log(L"explorer: could not be started again (%lu)", error);
        return;
    }
    CloseHandle(pi.hThread), CloseHandle(pi.hProcess);
    Log(L"explorer: started again (%lu)", pi.dwProcessId);
}

ExplorerRest::ExplorerRest(HWND notify, UINT msg) : notify_(notify), msg_(msg), stop_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}

ExplorerRest::~ExplorerRest()
{
    RestoreForExit();
    CloseHandle(stop_);
}

void ExplorerRest::SetMode(ExplorerMode mode)
{
    if (mode == mode_)
        return;
    mode_ = mode;
    tried_ = trimmed_ = false;
    if (mode == ExplorerMode::Off && IsElevatedProcess())
        Log(L"explorer: WuYou runs as administrator and starts apps without those rights through Explorer; it stays");
    if (mode != ExplorerMode::Off && state_ == ExplorerState::Out)
        StartExplorerIfLeftOut();
    if (mode == ExplorerMode::Normal && lowered_) {
        if (const winrt::handle process{OpenProcess(PROCESS_SET_INFORMATION, FALSE, lowered_)}; process && lowered_ == ExplorerPid())
            SetMemoryPriority(process.get(), MEMORY_PRIORITY_NORMAL);
        lowered_ = 0;
    }
}

void ExplorerRest::Tick(bool rested)
{
    if (mode_ != ExplorerMode::Normal && state_ == ExplorerState::In && (rested || !trimmed_) && ShellTaskbarAgeMs() >= kExplorerSettledMs)
        Trim();
}

void ExplorerRest::Trim()
{
    trimmed_ = true;
    const DWORD pid = ExplorerPid();
    if (!ShellIsExplorer(pid))
        return;
    const winrt::handle process{OpenProcess(PROCESS_SET_QUOTA | PROCESS_SET_INFORMATION | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)};
    if (!process)
        return;
    if (lowered_ != pid) {
        SetMemoryPriority(process.get(), MEMORY_PRIORITY_BELOW_NORMAL);
        lowered_ = pid;
    }
    PROCESS_MEMORY_COUNTERS before{sizeof(before)}, after{sizeof(after)};
    GetProcessMemoryInfo(process.get(), &before, sizeof(before));
    EmptyWorkingSet(process.get());
    GetProcessMemoryInfo(process.get(), &after, sizeof(after));
    Log(L"explorer: working set %zu -> %zu MB", size_t(before.WorkingSetSize >> 20), size_t(after.WorkingSetSize >> 20));
}

bool ExplorerRest::ShouldClose() const
{
    return mode_ == ExplorerMode::Off && !tried_ && ShouldCloseExplorer(mode_, state_, tried_, IsElevatedProcess(), ShellTaskbarAgeMs()) &&
           !HasOpenWindows(ExplorerPid());
}

void ExplorerRest::Close(const std::function<void()>& before)
{
    tried_ = true;
    state_ = ExplorerState::Closing;
    if (worker_.joinable())
        worker_.join();
    before();
    worker_ = std::thread([this] {
        const bool ok = CloseExplorer(stop_, session_);
        PostMessageW(notify_, msg_, ok, 0);
    });
}

void ExplorerRest::Closed(bool ok)
{
    if (worker_.joinable())
        worker_.join();
    if (state_ != ExplorerState::Closing)
        return;
    state_ = ok ? ExplorerState::Out : ExplorerState::In;
    if (!ok)
        return StartExplorerIfLeftOut(); // only if it has closed after all
    lowered_ = 0;
    Log(L"explorer: closed; WuYou starts it again when it quits");
    if (mode_ != ExplorerMode::Off)
        StartExplorerIfLeftOut(); // the setting changed meanwhile
}

bool ExplorerRest::CameBack()
{
    if (state_ != ExplorerState::Out || !ExplorerPid())
        return false;
    state_ = ExplorerState::In;
    trimmed_ = false;
    DeleteFileW(MarkPath().c_str());
    return true;
}

void ExplorerRest::RestoreForExit()
{
    if (worker_.joinable()) {
        SetEvent(stop_);
        if (const DWORD session = session_; session != kNoSession)
            RmCancelCurrentTask(session);
        worker_.join();
    }
    if (state_ != ExplorerState::In)
        StartExplorerIfLeftOut(kStayMs);
    state_ = ExplorerState::In;
    SetMode(ExplorerMode::Normal);
}

} // namespace wuyou
