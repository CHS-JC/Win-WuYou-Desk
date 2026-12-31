#include "app_launch.h"

#include "guard_process.h"
#include "host_messages.h"
#include "lifecycle_server.h"
#include "localization.h"
#include "log.h"
#include "settings.h"
#include "shell/app_registration.h"
#include "shell/desktop_agent_host.h"
#include "shell/logon_task.h"
#include "shell/process_integrity.h"
#include "shell/shell_handover.h"
#include "shell/shell_launch.h"
#include "shell/undo_lasting.h"
#include "win32_path.h"

#include <commctrl.h>
#include <shellapi.h>

#include <winrt/base.h>

#include <chrono>
#include <thread>
#include <vector>

namespace wuyou {

namespace {

struct WuYouWindowInfo {
    DWORD pid = 0;
    std::wstring imagePath;
};

WuYouWindowInfo VerifiedWuYouWindowInfo(HWND window)
{
    if (!window)
        return {};
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (!pid)
        return {};
    const std::wstring image = ProcessImagePath(pid);
    const size_t slash = image.find_last_of(L"\\/");
    const std::wstring base = slash == std::wstring::npos ? image : image.substr(slash + 1);
    if (!image.empty() && FoldCase(base) == L"wuyou.exe")
        return {pid, image};
    return {};
}

bool AdvanceGenerationOrRelease(HANDLE mutex, int& exitCode, const wchar_t* reason)
{
    if (AdvanceInstanceGeneration())
        return true;
    Log(L"core: could not advance instance generation (%s); exiting", reason);
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    exitCode = 1;
    return false;
}

bool SignalOtherOpenSettings(HWND other)
{
    if (other && PostMessageW(other, WM_OPEN_SETTINGS, 0, 0) != 0)
        return true;
    const DWORD err = other ? GetLastError() : ERROR_ACCESS_DENIED;
    if (other && err != ERROR_ACCESS_DENIED)
        return false;
    const std::wstring selfExe = ModulePath();
    const bool sameOrUnknown = !other || SameExecutableWindow(other, selfExe);
    const WuYouWindowInfo otherInfo = VerifiedWuYouWindowInfo(other);
    if (!sameOrUnknown && otherInfo.imagePath.empty())
        return false;
    LifecycleReply reply;
    return SendLifecycleCommand(L"open-settings", {}, &reply, {}, 2000, otherInfo.pid, sameOrUnknown ? selfExe : otherInfo.imagePath) && reply.ok;
}

// Longer than it takes to bring Windows Explorer back (shell/explorer_rest.cpp).
constexpr DWORD kQuitMs = 30000;

bool QuitOtherInstance(HWND other, DWORD timeoutMs, const std::wstring& expectedExePath = {})
{
    const WuYouWindowInfo otherInfo = VerifiedWuYouWindowInfo(other);
    DWORD pid = otherInfo.pid;
    if (!pid) {
        LifecycleReply ping;
        if (SendLifecycleCommand(L"ping", {}, &ping, {}, 2000, 0, expectedExePath) && ping.ok)
            pid = ping.pid;
    }
    HANDLE process = pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : nullptr;
    bool sent = other && PostMessageW(other, WM_CLOSE, 0, 0) != 0;
    if (!sent) {
        const DWORD err = other ? GetLastError() : ERROR_ACCESS_DENIED;
        if (!other || err == ERROR_ACCESS_DENIED) {
            LifecycleReply reply;
            sent = SendLifecycleCommand(L"quit", {}, &reply, {}, 2000, pid, expectedExePath) && reply.ok;
        }
    }
    if (!sent) {
        if (process)
            CloseHandle(process);
        return false;
    }
    bool exited = false;
    if (process) {
        exited = WaitForSingleObject(process, timeoutMs) == WAIT_OBJECT_0;
        CloseHandle(process);
    } else {
        const ULONGLONG deadline = GetTickCount64() + timeoutMs;
        while (GetTickCount64() < deadline) {
            LifecycleReply ping;
            if (!SendLifecycleCommand(L"ping", {}, &ping, {}, 250, pid, expectedExePath) || !ping.ok) {
                exited = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    }
    WaitForGuard();
    return exited;
}

// Not asked any more: hung, or it did not go. Only a WuYou; its guard then sees to Windows, as after a crash.
bool EndOtherInstance(HWND other)
{
    const WuYouWindowInfo info = VerifiedWuYouWindowInfo(other);
    HANDLE process = info.pid ? OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, info.pid) : nullptr;
    if (!process)
        return !IsWindow(other);
    Log(L"core: WuYou (%lu) does not quit, ended", info.pid);
    TerminateProcess(process, 1);
    const bool ended = WaitForSingleObject(process, 10000) == WAIT_OBJECT_0;
    CloseHandle(process);
    WaitForGuard();
    return ended;
}

constexpr DWORD kAnswerMs = 8000, kGoneMs = 12000;

ULONGLONG StartedAt(HANDLE process)
{
    FILETIME created{}, exited{}, kernel{}, user{};
    return GetProcessTimes(process, &created, &exited, &kernel, &user) ? ULONGLONG(created.dwHighDateTime) << 32 | created.dwLowDateTime : 0;
}

// What is left of a WuYou from this folder that has no window any more: it crashed or closed and hangs in that. Its guard
// and its desktop go too; this start sees to Windows itself.
void EndLeftovers(const std::wstring& selfExe)
{
    const ULONGLONG self = StartedAt(GetCurrentProcess());
    DWORD session = 0;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session))
        return;
    for (const DWORD pid : ProcessesNamed(L"WuYou.exe")) {
        if (FindWindowW(kHostClass, nullptr)) // another one has started by now
            return;
        if (pid == GetCurrentProcessId())
            continue;
        const winrt::handle process{OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)};
        const ULONGLONG its = process ? StartedAt(process.get()) : 0;
        if (!its || its >= self) // one started after this one waits just the same
            continue;
        // While the handle is open the number stays this process's: what is asked by it now is about the one that is ended.
        DWORD in = 0;
        if (!ProcessIdToSessionId(pid, &in) || in != session || FoldCase(ProcessImagePath(pid)) != FoldCase(selfExe))
            continue;
        Log(L"core: a WuYou without a window is left (%lu), ended", pid);
        TerminateProcess(process.get(), 1);
        WaitForSingleObject(process.get(), 5000);
    }
}

// WuYou runs already, and is only to show itself. One that crashed or hangs kept every new start from working, without a
// word: it is ended, and this one takes its place. True: `mutex` is this process's now.
bool TakeOverIfHung(HANDLE mutex, HWND other, const std::wstring& selfExe)
{
    if (!mutex)
        return false; // it runs as administrator: not ours to judge
    const auto ours = [mutex](DWORD ms) {
        const DWORD wait = WaitForSingleObject(mutex, ms);
        return wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED;
    };
    DWORD_PTR answer = 0;
    if (other && SendMessageTimeoutW(other, WM_NULL, 0, 0, SMTO_NORMAL, kAnswerMs, &answer))
        return false;
    if (other && IsWindow(other)) {
        Log(L"core: the WuYou that runs does not answer");
        if (!EndOtherInstance(other))
            return false;
        return ours(5000);
    }
    // No window (any more): it starts or closes just now, or it never got to the end of that.
    if (ours(kGoneMs))
        return true;
    if (FindWindowW(kHostClass, nullptr))
        return false;
    EndLeftovers(selfExe);
    return ours(5000);
}

constexpr UINT kSay = MB_SETFOREGROUND | MB_TOPMOST;

// The way back to plain Windows at any time: from the settings, from RestoreWindows.cmd beside WuYou.exe, and as the first
// step of the uninstaller (quiet). 0: all is as it was; 1: WuYou still runs, nothing done; 2: something could not be put back.
int RestoreCommand(bool quiet)
{
    if (!quiet &&
        MessageBoxW(
            nullptr,
            Tr(L"Put Windows back as it was before WuYou? WuYou quits and no longer starts with Windows. Your windows stay open and your settings are kept: start WuYou again and all is as you have it now."),
            L"WuYou", MB_YESNO | MB_ICONQUESTION | kSay) != IDYES)
        return 0;
    const std::wstring selfExe = ModulePath();
    HWND other = FindWindowForExecutable(kHostClass, selfExe);
    // Another copy is running: to the user it is WuYou like this one; one that is uninstalled leaves it alone.
    const HWND copy = other ? nullptr : FindWindowW(kHostClass, nullptr);
    if (!quiet && copy)
        other = copy;
    if (other && !QuitOtherInstance(other, kQuitMs, copy ? VerifiedWuYouWindowInfo(copy).imagePath : selfExe) && !EndOtherInstance(other)) {
        Log(L"restore: WuYou could not be ended, nothing changed");
        if (!quiet)
            MessageBoxW(nullptr, Tr(L"WuYou could not be ended. If it runs as administrator, quit it from its own menu, then try again."), L"WuYou",
                        MB_ICONWARNING | kSay);
        return 1;
    }
    if (quiet && copy) {
        ForgetProgram(selfExe);
        return 0;
    }
    const bool windows = RestoreWindows();
    const bool all = ForgetProgram(selfExe) && windows;
    if (!quiet)
        MessageBoxW(
            nullptr,
            all ?
                Tr(L"Windows is as it was before WuYou. To have WuYou back, start it again.") :
                Tr(L"Something could not be put back. Sign out of Windows and in again, then try once more; core.log in WuYou's data folder says what it was."),
            L"WuYou", (all ? MB_ICONINFORMATION : MB_ICONWARNING) | kSay);
    return all ? 0 : 2;
}

// None: not to be uninstalled. Else whether the settings go too.
std::optional<bool> AskUninstall()
{
    const wchar_t* question = Tr(L"Uninstall WuYou?");
    const wchar_t* says =
        Tr(L"Everything WuYou has changed in Windows is put back as it was. Your settings and the widgets' layout are kept, unless you want them deleted too.");
    // Not linked: the entry exists only in the version of the library that the manifest asks for.
    const auto show = reinterpret_cast<decltype(&TaskDialogIndirect)>(GetProcAddress(LoadLibraryW(L"comctl32.dll"), "TaskDialogIndirect"));
    const TASKDIALOG_BUTTON buttons[] = {{IDYES, Tr(L"Uninstall")}};
    TASKDIALOGCONFIG config{sizeof(config)};
    config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION;
    config.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    config.pszWindowTitle = L"WuYou";
    config.pszMainInstruction = question;
    config.pszContent = says;
    config.cButtons = ARRAYSIZE(buttons);
    config.pButtons = buttons;
    config.nDefaultButton = IDCANCEL;
    config.pszVerificationText = Tr(L"Delete my settings too");
    int button = IDCANCEL;
    BOOL settingsToo = FALSE;
    if (!show || FAILED(show(&config, &button, nullptr, &settingsToo))) {
        settingsToo = FALSE;
        button =
            MessageBoxW(nullptr, (std::wstring(question) + L"\n\n" + says).c_str(), L"WuYou", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2 | MB_SETFOREGROUND);
    }
    return button == IDYES ? std::optional(settingsToo != FALSE) : std::nullopt;
}

void OpenSettingsImpl(const wchar_t* page, bool showErrorUi)
{
    const std::wstring dir = ExeDir();
    std::vector<std::wstring> candidates = {dir + L"\\Settings\\WuYou.Settings.exe", dir + L"\\WuYou.Settings.exe"};
    // A development build (native\build\win-x64\Release): the packaged settings app of the same repository.
    for (std::wstring up = dir; IsDevelopmentBuild(); candidates.push_back(up + L"\\dist\\Development\\WuYou\\Settings\\WuYou.Settings.exe")) {
        const size_t pos = up.find_last_of(L'\\');
        if (pos == std::wstring::npos || pos <= 2)
            break;
        up.resize(pos);
    }
    const std::wstring args = FormatSettingsLaunchArgs(page, DataDirectoryArgs());
    for (const std::wstring& exe : candidates) {
        if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES)
            continue;
        // The settings app keeps a single instance itself and activates it; fail closed if delegation fails.
        LaunchRequest req;
        req.target = exe;
        req.parameters = args;
        req.kind = LaunchTargetKind::Executable;
        req.privilege = LaunchPrivilege::ShellDefault;
        req.show = SW_SHOWNORMAL;
        const LaunchResult result = ShellLaunch(req);
        if (result.outcome == LaunchOutcome::Succeeded)
            return;
        Log(L"settings: could not launch %s (outcome=%d, err=%lu)", exe.c_str(), int(result.outcome), result.error);
        return;
    }
    Log(L"settings: WuYou.Settings.exe not found next to %s", dir.c_str());
    if (showErrorUi) {
        MessageBoxW(nullptr, Tr(L"WuYou.Settings.exe was not found. Make sure the Settings folder in the installation directory is complete."), L"WuYou",
                    MB_ICONWARNING);
    }
}

} // namespace

std::wstring ExeDir() { return ParentDirectoryPath(ModulePath()); }

// page: the settings app opens on it ("widgets"); an open window just comes to the front.
void OpenSettings(const wchar_t* page) { OpenSettingsImpl(page, true); }

void OpenSettingsQuiet(const wchar_t* page) { OpenSettingsImpl(page, false); }

std::thread StartLogonUpdate(const Settings& settings)
{
    if (!ShouldSyncStartupOnLaunch(IsDevelopmentBuild(), IsRegisteredApplication(ExeDir()), settings.startOnLogin,
                                   StartupTurnedOff(ParseStartupMode(settings.startupMode))))
        return {};
    return std::thread([mode = settings.startupMode] {
        if (!UpdateLogonTask(true, mode))
            Log(L"startup: could not update the Windows logon entry");
    });
}

std::optional<int> HandleLaunchCommand(const CoreLaunchOptions& launch, HINSTANCE instance)
{
    if (launch.uninstall) {
        const std::optional<bool> settingsToo = AskUninstall();
        if (!settingsToo)
            return 0;
        wchar_t system[MAX_PATH]{};
        GetSystemDirectoryW(system, MAX_PATH);
        const std::wstring powershell = std::wstring(system) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
        const std::wstring arguments = L"-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File \"" + ExeDir() + L"\\Uninstall.ps1\" -Confirmed" +
                                       (*settingsToo ? L" -RemoveSettings" : L"");
        return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", powershell.c_str(), arguments.c_str(), nullptr, SW_HIDE)) > 32 ? 0 : 1;
    }
    if (launch.desktopAgent)
        return launch.desktopAgentCorePid ?
                   RunDesktopAgent(launch.desktopAgentCorePid, launch.desktopAgentGeneration, instance ? instance : GetModuleHandleW(nullptr)) :
                   1;
    if (launch.guard)
        return launch.guardPid ? RunGuard(launch.guardPid, kHostClass, launch.guardGeneration) : 1;
    if (launch.restore)
        return RestoreCommand(launch.quiet);
    if (!launch.exitRequested)
        return std::nullopt;
    const std::wstring selfExe = ModulePath();
    HWND other = FindWindowForExecutable(kHostClass, selfExe);
    if (!other)
        return 0;
    return QuitOtherInstance(other, kQuitMs, selfExe) ? 0 : 1;
}

bool ReplaceOtherInstanceIfConfirmed(HWND other, bool same, const std::wstring& selfExe)
{
    if (!same && other &&
        MessageBoxW(nullptr, Tr(L"WuYou is running from another location. Quit it and use the version in this folder?"), L"WuYou",
                    MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND) != IDYES) {
        return false;
    }
    if (same || !other)
        return QuitOtherInstance(other, kQuitMs, selfExe);
    const WuYouWindowInfo otherInfo = VerifiedWuYouWindowInfo(other);
    if (!otherInfo.imagePath.empty())
        return QuitOtherInstance(other, kQuitMs, otherInfo.imagePath);
    Log(L"core: refusing to replace other instance because its executable path could not be verified");
    return false;
}

HANDLE AcquireInstanceMutex(int& exitCode, bool replace)
{
    KernelObjectSecurity security = KernelObjectSecurity::CreateSameUserMutex();
    if (!security.Valid()) {
        Log(L"core: could not build security descriptor for instance mutex (%lu)", GetLastError());
        exitCode = 1;
        return nullptr;
    }
    HANDLE mutex = CreateMutexExW(security.Get(), kInstanceMutex, CREATE_MUTEX_INITIAL_OWNER, MUTEX_ALL_ACCESS);
    const DWORD err = GetLastError();
    if (!mutex && err != ERROR_ACCESS_DENIED) {
        exitCode = 1;
        return nullptr;
    }
    if (mutex && err != ERROR_ALREADY_EXISTS) {
        if (!AdvanceGenerationOrRelease(mutex, exitCode, L"initial"))
            return nullptr;
        return mutex;
    }
    const std::wstring selfExe = ModulePath();
    HWND other = FindWindowW(kHostClass, nullptr);
    const bool same = other && SameExecutableWindow(other, selfExe);
    if ((same || !other) && !replace) {
        if (TakeOverIfHung(mutex, other, selfExe)) {
            WaitForGuard();
            if (!AdvanceGenerationOrRelease(mutex, exitCode, L"hung instance"))
                return nullptr;
            Log(L"core: took over from one that hung");
            return mutex;
        }
        SignalOtherOpenSettings(FindWindowW(kHostClass, nullptr));
        if (mutex)
            CloseHandle(mutex);
        exitCode = 0;
        return nullptr;
    }
    const bool replaced = (other || replace || err == ERROR_ACCESS_DENIED) && ReplaceOtherInstanceIfConfirmed(other, same, selfExe);
    if (!replaced && replace && mutex && err == ERROR_ALREADY_EXISTS) {
        const DWORD wait = WaitForSingleObject(mutex, kQuitMs);
        if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED) {
            WaitForGuard();
            if (!AdvanceGenerationOrRelease(mutex, exitCode, L"exiting takeover"))
                return nullptr;
            Log(L"core: took over from an exiting instance");
            return mutex;
        }
    }
    if (mutex)
        CloseHandle(mutex);
    if (!replaced) {
        exitCode = 0;
        return nullptr;
    }
    mutex = CreateMutexExW(security.Get(), kInstanceMutex, CREATE_MUTEX_INITIAL_OWNER, MUTEX_ALL_ACCESS);
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (mutex)
            CloseHandle(mutex);
        exitCode = 0;
        return nullptr;
    }
    if (!AdvanceGenerationOrRelease(mutex, exitCode, L"replacement takeover"))
        return nullptr;
    Log(L"core: took over from %s", same ? L"an existing instance" : L"the copy at another location");
    return mutex;
}

} // namespace wuyou
