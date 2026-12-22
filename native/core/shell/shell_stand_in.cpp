#include "shell/shell_stand_in.h"

#include "log.h"
#include "settings.h"
#include "shell/own_app_bars.h"
#include "shell/process_integrity.h"
#include "shell/shell_taskbar.h"
#include "win32_path.h"

#include <tlhelp32.h>
#include <userenv.h>
#include <winrt/base.h>

#include <filesystem>
#include <format>

namespace wuyou {

namespace {

constexpr wchar_t kDesktopProgram[] = L"WuYouFiles.exe";
constexpr wchar_t kAppRuntime[] = L"ShellAppRuntime.exe";
constexpr int kDesktopStarts = 4; // one that keeps ending is left alone
constexpr DWORD kStepMs = 50;

void WaitAStep() { WaitForSingleObject(GetCurrentProcess(), kStepMs); }

bool Running(HANDLE process) { return process && WaitForSingleObject(process, 0) == WAIT_TIMEOUT; }

void Drop(HANDLE& handle)
{
    if (handle)
        CloseHandle(handle);
    handle = nullptr;
}

std::wstring BesideWuYou(const wchar_t* name)
{
    const std::wstring exe = ModulePath();
    const size_t slash = exe.find_last_of(L'\\');
    return slash == std::wstring::npos ? std::wstring{} : exe.substr(0, slash + 1) + name;
}

std::wstring System32(const wchar_t* name)
{
    wchar_t dir[MAX_PATH] = {};
    return GetSystemDirectoryW(dir, MAX_PATH) ? std::wstring(dir) + L"\\" + name : std::wstring{};
}

bool There(const std::wstring& path) { return !path.empty() && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

std::wstring FilesDirectory()
{
    const std::wstring dir = DataDirectory() + L"\\files";
    std::error_code error;
    std::filesystem::create_directories(dir, error);
    return dir;
}

bool RunsInThisSession(const wchar_t* name)
{
    DWORD own = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &own);
    const HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (all == INVALID_HANDLE_VALUE)
        return false;
    bool found = false;
    PROCESSENTRY32W p{sizeof(p)};
    for (BOOL ok = Process32FirstW(all, &p); ok && !found; ok = Process32NextW(all, &p)) {
        DWORD session = 0;
        found = _wcsicmp(p.szExeFile, name) == 0 && ProcessIdToSessionId(p.th32ProcessID, &session) && session == own;
    }
    CloseHandle(all);
    return found;
}

// Explorer's own note that this session's startup apps have been started. ShellAppRuntime starts them itself where it is
// missing, those turned off in Task Manager too. Windows forgets it at the sign-out.
bool MarkStartupAppsDone()
{
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    const std::wstring path = std::format(L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\SessionInfo\\{}\\RunStuffHasBeenRun", session);
    HKEY key = nullptr;
    const LSTATUS error = RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, REG_OPTION_VOLATILE, KEY_READ, nullptr, &key, nullptr);
    if (key)
        RegCloseKey(key);
    return error == ERROR_SUCCESS;
}

// Ends with its last handle, WuYou's: a crash included. What a member starts is no member.
HANDLE MakeJob()
{
    const HANDLE job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK;
    if (job && !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) {
        CloseHandle(job);
        return nullptr;
    }
    return job;
}

// Without a taskbar a minimized window would stay as a small title bar at the bottom of the screen. Explorer sets the
// same as it starts.
void HideMinimizedWindows()
{
    MINIMIZEDMETRICS metrics{sizeof(metrics)};
    if (SystemParametersInfoW(SPI_GETMINIMIZEDMETRICS, sizeof(metrics), &metrics, 0) && !(metrics.iArrange & ARW_HIDE)) {
        metrics.iArrange |= ARW_HIDE;
        SystemParametersInfoW(SPI_SETMINIMIZEDMETRICS, sizeof(metrics), &metrics, 0);
    }
}

} // namespace

bool EndStandIns(DWORD patience)
{
    const ULONGLONG until = GetTickCount64() + patience;
    HWND asked = nullptr;
    while (const HWND desktop = OwnDesktop()) {
        if (desktop != asked)
            PostMessageW(desktop, RegisterWindowMessageW(L"WuYou.Desktop.Quit"), 0, 0);
        asked = desktop;
        if (GetTickCount64() >= until) {
            Log(L"stand-in: our desktop does not answer");
            break;
        }
        WaitAStep();
    }
    const std::wstring runtime = System32(kAppRuntime);
    for (;;) {
        DWORD pid = 0;
        if (const HWND shell = GetShellWindow())
            GetWindowThreadProcessId(shell, &pid);
        if (!pid)
            return true;
        if (_wcsicmp(ProcessImagePath(pid).c_str(), runtime.c_str()) != 0 || GetTickCount64() >= until)
            return false;
        WaitAStep();
    }
}

bool StartWithUserEnvironment(const std::wstring& program, std::wstring commandLine, DWORD flags, const std::wstring& more, PROCESS_INFORMATION& pi)
{
    winrt::handle token;
    void* environment = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY | TOKEN_DUPLICATE, token.put()))
        CreateEnvironmentBlock(&environment, token.get(), FALSE);
    std::wstring block;
    if (environment && !more.empty()) {
        const wchar_t* end = static_cast<const wchar_t*>(environment);
        while (*end)
            end += wcslen(end) + 1;
        block.assign(static_cast<const wchar_t*>(environment), end);
        block.append(more).append(2, L'\0');
    }
    STARTUPINFOW si{sizeof(si)};
    void* use = block.empty() ? environment : block.data();
    const BOOL started = CreateProcessW(program.c_str(), commandLine.empty() ? nullptr : commandLine.data(), nullptr, nullptr, FALSE,
                                        CREATE_UNICODE_ENVIRONMENT | flags, use, nullptr, &si, &pi);
    const DWORD error = started ? ERROR_SUCCESS : GetLastError();
    if (environment)
        DestroyEnvironmentBlock(environment);
    SetLastError(error);
    return started != FALSE;
}

std::wstring ExplorerIconsPath() { return FilesDirectory() + L"\\desktop-explorer.txt"; }

void ShellStandIn::Start(HWND host)
{
    if (on_)
        return;
    on_ = true;
    desktopStarts_ = 0;
    HoldAppBars(host);
    HideMinimizedWindows();
    WriteStrips();
    StartDesktop();
    StartAppRuntime();
}

void ShellStandIn::StartDesktop()
{
    Drop(desktop_);
    const std::wstring program = BesideWuYou(kDesktopProgram);
    if (!There(program)) {
        Log(L"stand-in: %s is not there, no desktop icons", kDesktopProgram);
        desktopStarts_ = kDesktopStarts;
        return;
    }
    ++desktopStarts_;
    PROCESS_INFORMATION pi{};
    const std::wstring data = DataDirectoryArgs().empty() ? std::wstring{} : L"WUYOU_DATA_DIR=" + DataDirectory();
    if (!StartWithUserEnvironment(program, std::format(L"\"{}\" --desktop {}", program, GetCurrentProcessId()), 0, data, pi)) {
        Log(L"stand-in: the desktop could not be started (%lu)", GetLastError());
        return;
    }
    CloseHandle(pi.hThread);
    desktop_ = pi.hProcess;
    Log(L"stand-in: desktop started (%lu)", pi.dwProcessId);
}

void ShellStandIn::StartAppRuntime()
{
    const std::wstring program = System32(kAppRuntime);
    if (GetShellWindow() || !There(program) || RunsInThisSession(kAppRuntime))
        return;
    if (!MarkStartupAppsDone()) {
        Log(L"stand-in: Store apps stay without a shell, the startup apps would start twice");
        return;
    }
    if (!job_)
        job_ = MakeJob();
    PROCESS_INFORMATION pi{};
    if (!job_ || !StartWithUserEnvironment(program, {}, CREATE_SUSPENDED, {}, pi)) {
        Log(L"stand-in: %s could not be started (%lu)", kAppRuntime, GetLastError());
        return;
    }
    if (AssignProcessToJobObject(job_, pi.hProcess)) {
        ResumeThread(pi.hThread);
        runtime_ = pi.hProcess;
        Log(L"stand-in: %s started for the Store apps (%lu)", kAppRuntime, pi.dwProcessId);
    } else { // it could outlive WuYou and keep Explorer from the desktop
        Log(L"stand-in: %s not kept, no job for it (%lu)", kAppRuntime, GetLastError());
        TerminateProcess(pi.hProcess, 0);
        CloseHandle(pi.hProcess);
    }
    CloseHandle(pi.hThread);
}

bool ShellStandIn::Tick()
{
    if (!on_)
        return false;
    RenewWorkAreas();
    if (!Running(desktop_) && desktopStarts_ < kDesktopStarts) {
        Log(L"stand-in: the desktop has ended");
        StartDesktop();
    }
    const HWND desktop = OwnDesktop();
    if (desktop == seen_)
        return false;
    seen_ = desktop;
    return desktop != nullptr;
}

void ShellStandIn::Stop(bool explorerIsBack)
{
    if (!on_)
        return;
    on_ = false;
    seen_ = nullptr;
    if (job_)
        TerminateJobObject(job_, 0);
    if (runtime_)
        WaitForSingleObject(runtime_, kStandInGoneMs);
    Drop(runtime_), Drop(job_);
    if (Running(desktop_) && !OwnDesktop())
        TerminateProcess(desktop_, 0); // only just started: it would come up over Explorer's
    Drop(desktop_);
    EndStandIns();
    ReleaseAppBars(!explorerIsBack);
    Log(L"stand-in: gone");
}

void ShellStandIn::KeepClear(const std::vector<RECT>& strips)
{
    std::wstring text;
    for (const RECT& r : strips)
        text += std::format(L"{}\t{}\t{}\t{}\n", r.left, r.top, r.right, r.bottom);
    if (text == strips_)
        return;
    strips_ = std::move(text);
    if (!on_)
        return;
    WriteStrips();
    if (const HWND desktop = OwnDesktop())
        PostMessageW(desktop, WM_SETTINGCHANGE, SPI_SETWORKAREA, 0);
}

void ShellStandIn::WriteStrips()
{
    if (!WriteTextFile(FilesDirectory() + L"\\desktop-clear.txt", strips_))
        Log(L"stand-in: where the bar comes up could not be noted (%lu)", GetLastError());
}

} // namespace wuyou
