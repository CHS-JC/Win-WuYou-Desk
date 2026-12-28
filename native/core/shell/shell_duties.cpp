#include "shell/shell_duties.h"

#include "log.h"
#include "shell/patient_call.h"
#include "shell/shell_launch.h"
#include "shell/shell_stand_in.h"
#include "shell/stage_aside.h"
#include "shell/system_status.h"
#include "win32_path.h"

#include <dwmapi.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Control.h>

#include <algorithm>
#include <format>

namespace wuyou {

namespace {

WindowMoves g_moves;

constexpr wchar_t kClass[] = L"WuYouShellDuties";
constexpr LONG kParked = -32000; // where Windows itself puts a minimized window that is not shown

enum Key { kDesktop = 1, kMinimizeAll, kRun, kSettings, kProject, kFiles, kLeft, kRight, kUp, kDown, kRegion, kScreen, kScreenWin, kWindow };

struct Shortcut {
    int id;
    UINT mods, vk;
    const wchar_t* name;
};

constexpr Shortcut kShortcuts[] = {
    {kDesktop, MOD_WIN | MOD_NOREPEAT, 'D', L"Win+D"},
    {kMinimizeAll, MOD_WIN | MOD_NOREPEAT, 'M', L"Win+M"},
    {kRun, MOD_WIN | MOD_NOREPEAT, 'R', L"Win+R"},
    {kSettings, MOD_WIN | MOD_NOREPEAT, 'I', L"Win+I"},
    {kProject, MOD_WIN | MOD_NOREPEAT, 'P', L"Win+P"},
    {kFiles, MOD_WIN | MOD_NOREPEAT, 'E', L"Win+E"},
    {kLeft, MOD_WIN, VK_LEFT, L"Win+Left"},
    {kRight, MOD_WIN, VK_RIGHT, L"Win+Right"},
    {kUp, MOD_WIN, VK_UP, L"Win+Up"},
    {kDown, MOD_WIN, VK_DOWN, L"Win+Down"},
    {kRegion, MOD_WIN | MOD_SHIFT | MOD_NOREPEAT, 'S', L"Win+Shift+S"},
    {kScreen, MOD_NOREPEAT, VK_SNAPSHOT, L"PrtSc"},
    {kScreenWin, MOD_WIN | MOD_NOREPEAT, VK_SNAPSHOT, L"Win+PrtSc"},
    {kWindow, MOD_ALT | MOD_NOREPEAT, VK_SNAPSHOT, L"Alt+PrtSc"},
};

// Undocumented, but what each taskbar has called since Windows NT.
void SetTaskWindow(HWND window)
{
    static const auto kSet = reinterpret_cast<BOOL(WINAPI*)(HWND)>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetTaskmanWindow"));
    if (kSet)
        kSet(window);
}

void HideMinimizedWindows()
{
    MINIMIZEDMETRICS metrics{sizeof(metrics)};
    if (SystemParametersInfoW(SPI_GETMINIMIZEDMETRICS, sizeof(metrics), &metrics, 0) && !(metrics.iArrange & ARW_HIDE)) {
        metrics.iArrange |= ARW_HIDE;
        SystemParametersInfoW(SPI_SETMINIMIZEDMETRICS, sizeof(metrics), &metrics, 0);
    }
    EnumWindows(
        [](HWND h, LPARAM) -> BOOL {
            RECT r{};
            if (IsWindowVisible(h) && IsIconic(h) && GetWindowRect(h, &r) && r.left > kParked + 2000)
                SetWindowPos(h, nullptr, kParked, kParked, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
            return TRUE;
        },
        0);
}

bool Cloaked(HWND h)
{
    DWORD cloaked = 0;
    return SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked;
}

// A program's window that can be minimized, not one of WuYou's or a desktop.
bool IsAppWindow(HWND h)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    const LONG_PTR style = GetWindowLongPtrW(h, GWL_STYLE), ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    return IsWindowVisible(h) && !IsIconic(h) && !Cloaked(h) && pid != GetCurrentProcessId() && (style & WS_MINIMIZEBOX) && !(ex & WS_EX_TOOLWINDOW) &&
           !(ex & WS_EX_NOACTIVATE);
}

// Windows' own setting "Use the Print screen key to open screen capture"; on until it is turned off.
bool PrintScreenPicksRegion()
{
    DWORD on = 1, size = sizeof(on);
    const LSTATUS got = RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Keyboard", L"PrintScreenKeyForSnippingEnabled", RRF_RT_REG_DWORD, nullptr, &on, &size);
    return got != ERROR_SUCCESS || on != 0;
}

void Open(const wchar_t* target, LaunchTargetKind kind, const wchar_t* parameters = L"")
{
    LaunchRequest request;
    request.target = target;
    request.parameters = parameters;
    request.verb = L"open";
    request.kind = kind;
    ShellLaunchAsync(std::move(request));
}

RECT WorkAreaOf(HWND h)
{
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
    return mi.rcWork;
}

void Zoom(HWND h, int show)
{
    if ((show == SW_MAXIMIZE) != (IsZoomed(h) != FALSE) && g_moves.zoom && g_moves.zoom(h, [h, show] { ShowWindowAsync(h, show); }))
        return;
    ShowWindowAsync(h, show);
}

void MoveByArrow(int key)
{
    const HWND h = GetForegroundWindow();
    if (!h || !IsAppWindow(h))
        return;
    const bool sizable = (GetWindowLongPtrW(h, GWL_STYLE) & WS_THICKFRAME) != 0;
    if (key == kUp) {
        if (GetWindowLongPtrW(h, GWL_STYLE) & WS_MAXIMIZEBOX)
            Zoom(h, SW_MAXIMIZE);
        return;
    }
    if (key == kDown) {
        if (IsZoomed(h))
            Zoom(h, SW_RESTORE);
        else if (!g_moves.minimize || !g_moves.minimize(h, [h] { ShowWindowAsync(h, SW_MINIMIZE); }))
            ShowWindowAsync(h, SW_MINIMIZE);
        return;
    }
    if (!sizable)
        return;
    // Its visible frame is to fill the half: Windows' shadow around it is part of the window.
    RECT half = HalfOf(WorkAreaOf(h), key == kLeft), window{}, seen{};
    if (g_moves.move && g_moves.move(h, half))
        return;
    if (IsZoomed(h))
        ShowWindowAsync(h, SW_RESTORE);
    if (!IsZoomed(h) && GetWindowRect(h, &window) && SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &seen, sizeof(seen)))) {
        half.left -= seen.left - window.left, half.top -= seen.top - window.top;
        half.right += window.right - seen.right, half.bottom += window.bottom - seen.bottom;
    }
    SetWindowPos(h, nullptr, half.left, half.top, half.right - half.left, half.bottom - half.top, SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
}

enum class Media { Toggle, Play, Pause, Stop, Next, Previous };

winrt::fire_and_forget CommandMedia(Media command)
{
    using namespace winrt::Windows::Media::Control;
    try {
        const auto manager = co_await GlobalSystemMediaTransportControlsSessionManager::RequestAsync();
        const auto session = manager.GetCurrentSession();
        if (!session)
            co_return;
        switch (command) {
        case Media::Toggle: co_await session.TryTogglePlayPauseAsync(); break;
        case Media::Play: co_await session.TryPlayAsync(); break;
        case Media::Pause: co_await session.TryPauseAsync(); break;
        case Media::Stop: co_await session.TryStopAsync(); break;
        case Media::Next: co_await session.TrySkipNextAsync(); break;
        case Media::Previous: co_await session.TrySkipPreviousAsync(); break;
        }
    } catch (const winrt::hresult_error& e) {
        Log(L"duties: a media key was not answered (0x%08lX)", static_cast<unsigned long>(e.code().value));
    }
}

} // namespace

void SetWindowMoves(WindowMoves moves) { g_moves = std::move(moves); }

RECT HalfOf(const RECT& work, bool left)
{
    const LONG middle = work.left + (work.right - work.left) / 2;
    return left ? RECT{work.left, work.top, middle, work.bottom} : RECT{middle, work.top, work.right, work.bottom};
}

RECT InsideOf(const RECT& window, const RECT& work)
{
    const LONG w = window.right - window.left, h = window.bottom - window.top;
    if (w <= 0 || h <= 0 || w > work.right - work.left || h > work.bottom - work.top)
        return window;
    const LONG x = std::clamp(window.left, work.left, work.right - w), y = std::clamp(window.top, work.top, work.bottom - h);
    return {x, y, x + w, y + h};
}

bool TakeScreenshot(Capture what)
{
    const std::wstring program = FilesProgramPath();
    const wchar_t* mode = what == Capture::Region ? L"region" : what == Capture::Screen ? L"screen" : L"window";
    PROCESS_INFORMATION pi{};
    if (program.empty() || !StartWithUserEnvironment(program, std::format(L"\"{}\" --snip {}", program, mode), 0, {}, pi)) {
        Log(L"duties: no picture of the screen, WuYouFiles.exe does not start (%lu)", GetLastError());
        return false;
    }
    AllowSetForegroundWindow(pi.dwProcessId);
    CloseHandle(pi.hThread), CloseHandle(pi.hProcess);
    return true;
}

ShellDuties::ShellDuties(HWND host) : shellHook_(RegisterWindowMessageW(L"SHELLHOOK"))
{
    const auto instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(host, GWLP_HINSTANCE));
    WNDCLASSW wc{};
    wc.lpfnWndProc = &ShellDuties::Proc;
    wc.hInstance = instance;
    wc.lpszClassName = kClass;
    RegisterClassW(&wc);
    window_ = CreateWindowExW(WS_EX_TOOLWINDOW, kClass, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, this);
    if (!window_) {
        Log(L"duties: no window (%lu)", GetLastError());
        return;
    }
    HideMinimizedWindows();
    SetTaskWindow(window_);
    RegisterShellHookWindow(window_);
    std::wstring taken;
    for (const Shortcut& s : kShortcuts) {
        if (RegisterHotKey(window_, s.id, s.mods, s.vk))
            keys_.push_back(s.id);
        else
            taken += (taken.empty() ? L"" : L", ") + std::wstring(s.name);
    }
    shown_ = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, nullptr, &ShellDuties::OnShown, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    Log(L"duties: %zu shortcuts%s%s", keys_.size(), taken.empty() ? L"" : L"; another program has ", taken.c_str());
}

ShellDuties::~ShellDuties()
{
    if (shown_)
        UnhookWinEvent(shown_);
    if (!window_)
        return;
    for (const int id : keys_)
        UnregisterHotKey(window_, id);
    DeregisterShellHookWindow(window_);
    SetTaskWindow(nullptr); // Explorer's taskbar takes the place only when it is free
    SetWindowLongPtrW(window_, GWLP_USERDATA, 0);
    DestroyWindow(window_);
}

LRESULT CALLBACK ShellDuties::Proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_NCCREATE)
        SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
    if (auto* self = reinterpret_cast<ShellDuties*>(GetWindowLongPtrW(h, GWLP_USERDATA))) {
        if (m == WM_HOTKEY)
            return self->OnHotKey(int(w)), 0;
        if (self->shellHook_ && m == self->shellHook_ && w == HSHELL_APPCOMMAND)
            return self->OnAppCommand(GET_APPCOMMAND_LPARAM(l));
    }
    return DefWindowProcW(h, m, w, l);
}

void CALLBACK ShellDuties::OnShown(HWINEVENTHOOK hook, DWORD event, HWND h, LONG object, LONG child, DWORD thread, DWORD time)
{
    if (HoldWinEvent(&ShellDuties::OnShown, hook, event, h, object, child, thread, time))
        return;
    if (object != OBJID_WINDOW || child != CHILDID_SELF || !IsWindowVisible(h) || IsIconic(h) || IsZoomed(h) || GetAncestor(h, GA_ROOT) != h ||
        stage_aside::Is(h))
        return;
    // Off every display: parked there on purpose. A bar or a popup that slides in is no dialog.
    RECT r{};
    if (!GetWindowRect(h, &r) || !MonitorFromWindow(h, MONITOR_DEFAULTTONULL) || (GetWindowLongPtrW(h, GWL_EXSTYLE) & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) ||
        !(GetWindowLongPtrW(h, GWL_STYLE) & WS_CAPTION))
        return;
    const RECT to = InsideOf(r, WorkAreaOf(h));
    if (to.left != r.left || to.top != r.top)
        SetWindowPos(h, nullptr, to.left, to.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
}

void ShellDuties::OnHotKey(int id)
{
    switch (id) {
    case kDesktop: return ToggleDesktop(false);
    case kMinimizeAll: return ToggleDesktop(true);
    case kRun: return Open(L"rundll32.exe", LaunchTargetKind::Executable, L"shell32.dll,#61");
    case kSettings: return Open(L"ms-settings:", LaunchTargetKind::Uri);
    case kProject: return Open(L"DisplaySwitch.exe", LaunchTargetKind::Executable);
    case kFiles: return Open(FilesProgramPath().c_str(), LaunchTargetKind::Executable);
    case kRegion: TakeScreenshot(Capture::Region); return;
    case kScreen: TakeScreenshot(PrintScreenPicksRegion() ? Capture::Region : Capture::Screen); return;
    case kScreenWin: TakeScreenshot(Capture::Screen); return;
    case kWindow: TakeScreenshot(Capture::Window); return;
    default: return MoveByArrow(id);
    }
}

bool ShellDuties::OnAppCommand(int command)
{
    switch (command) {
    case APPCOMMAND_VOLUME_UP: AdjustVolume(2); return true;
    case APPCOMMAND_VOLUME_DOWN: AdjustVolume(-2); return true;
    case APPCOMMAND_VOLUME_MUTE: ToggleMute(); return true;
    case APPCOMMAND_MEDIA_PLAY_PAUSE: CommandMedia(Media::Toggle); return true;
    case APPCOMMAND_MEDIA_PLAY: CommandMedia(Media::Play); return true;
    case APPCOMMAND_MEDIA_PAUSE: CommandMedia(Media::Pause); return true;
    case APPCOMMAND_MEDIA_STOP: CommandMedia(Media::Stop); return true;
    case APPCOMMAND_MEDIA_NEXTTRACK: CommandMedia(Media::Next); return true;
    case APPCOMMAND_MEDIA_PREVIOUSTRACK: CommandMedia(Media::Previous); return true;
    default: return false;
    }
}

// The windows go, and come back with the next press unless another one was opened meanwhile.
void ShellDuties::ToggleDesktop(bool onlyMinimize)
{
    std::vector<HWND> open;
    EnumWindows(
        [](HWND h, LPARAM l) -> BOOL {
            if (IsAppWindow(h))
                reinterpret_cast<std::vector<HWND>*>(l)->push_back(h);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&open));
    const bool staged = g_moves.toDesktop && g_moves.toDesktop(open);
    if (staged || !open.empty()) {
        for (const HWND h : open)
            ShowWindowAsync(h, SW_SHOWMINNOACTIVE);
        minimized_ = std::move(open);
        if (const HWND desktop = OwnDesktop())
            SetForegroundWindow(desktop);
        return;
    }
    if (onlyMinimize)
        return;
    if (g_moves.fromDesktop)
        g_moves.fromDesktop();
    for (auto h = minimized_.rbegin(); h != minimized_.rend(); ++h) // the lowest first
        if (IsWindow(*h) && IsIconic(*h))
            ShowWindowAsync(*h, SW_RESTORE);
    minimized_.clear();
}

} // namespace wuyou
