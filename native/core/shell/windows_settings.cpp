#include "shell/windows_settings.h"

#include "log.h"
#include "shell/shell_handover.h"
#include "shell/shell_stand_in.h"

#include <dwmapi.h>

#include <algorithm>
#include <cwctype>
#include <format>
#include <string_view>
#include <vector>

namespace wuyou {

namespace {

constexpr wchar_t kProgram[] = L"SystemSettings.exe";
constexpr std::wstring_view kAddress = L"ms-settings:", kApp = L"windows.immersivecontrolpanel_";
constexpr struct {
    std::wstring_view flyout;
    const wchar_t* page;
} kInstead[] = {{L"ms-availablenetworks:", L"ms-settings:network-wifi"}, {L"ms-settings-connectabledevices:", L"ms-settings:connecteddevices"}};

bool Seen(HWND window)
{
    DWORD cloaked = 0;
    RECT r{};
    return IsWindowVisible(window) && (IsIconic(window) || (GetWindowRect(window, &r) && !IsRectEmpty(&r) &&
                                                            (FAILED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) || !cloaked)));
}

struct Search {
    std::vector<DWORD> pids;
    HWND frame = nullptr;

    bool Theirs(HWND window) const
    {
        DWORD pid = 0;
        return GetWindowThreadProcessId(window, &pid) && std::ranges::find(pids, pid) != pids.end();
    }
};

// The window that the user sees: Windows' frame with one of Settings' in it, or one of its own.
HWND SettingsWindow()
{
    Search search{ProcessesNamed(kProgram)};
    if (search.pids.empty())
        return nullptr;
    EnumWindows(
        [](HWND h, LPARAM l) -> BOOL {
            auto* s = reinterpret_cast<Search*>(l);
            if (!Seen(h))
                return TRUE;
            bool theirs = s->Theirs(h);
            if (wchar_t cls[32] = {}; !theirs && GetClassNameW(h, cls, 32) && !wcscmp(cls, L"ApplicationFrameWindow")) {
                struct Inside {
                    const Search* search;
                    bool found = false;
                } inside{s};
                EnumChildWindows(
                    h,
                    [](HWND child, LPARAM p) -> BOOL {
                        auto* i = reinterpret_cast<Inside*>(p);
                        i->found = i->search->Theirs(child);
                        return !i->found;
                    },
                    reinterpret_cast<LPARAM>(&inside));
                theirs = inside.found;
            }
            if (theirs)
                s->frame = h;
            return !theirs;
        },
        reinterpret_cast<LPARAM>(&search));
    return search.frame;
}

class RealSettings final : public SettingsWorld {
public:
    RealSettings(const LaunchRequest& request, HANDLE stop) : request_(request), stop_(stop) { request_.settingsHere = true; }
    bool ShellUp() override { return GetShellWindow() != nullptr; }
    bool Showing() override { return SettingsWindow() != nullptr; }
    void EndUnseen() override { EndProcessesNamed(kProgram); }
    void Open(int attempt) override
    {
        // Through Explorer's program first, WinRust's way: it hands the address on and ends.
        if (attempt == 0 && PlainSettingsAddress(request_.target)) {
            wchar_t windows[MAX_PATH] = {};
            const UINT n = GetWindowsDirectoryW(windows, MAX_PATH);
            const std::wstring program = std::wstring(windows, n) + L"\\explorer.exe";
            PROCESS_INFORMATION pi{};
            AllowSetForegroundWindow(ASFW_ANY);
            if (n && StartWithUserEnvironment(program, std::format(L"\"{}\" {}", program, request_.target), 0, {}, pi)) {
                CloseHandle(pi.hThread), CloseHandle(pi.hProcess);
                return;
            }
        }
        if (const LaunchResult result = ShellLaunch(request_, 5000); result.outcome != LaunchOutcome::Succeeded)
            Log(L"settings: not started (0x%08lX)", result.error);
    }
    void Raise() override
    {
        const HWND window = SettingsWindow();
        if (!window || window == GetForegroundWindow())
            return;
        if (IsIconic(window))
            ShowWindowAsync(window, SW_RESTORE);
        SetForegroundWindow(window);
    }
    bool Pause(DWORD ms) override { return WaitForSingleObject(stop_, ms) == WAIT_TIMEOUT; }

private:
    LaunchRequest request_;
    HANDLE stop_;
};

} // namespace

std::optional<LaunchRequest> AsWindowsSettings(const LaunchRequest& request)
{
    if (request.settingsHere || request.captureProcess || (!request.verb.empty() && _wcsicmp(request.verb.c_str(), L"open") != 0))
        return std::nullopt;
    const auto starts = [&](std::wstring_view with) {
        return request.target.size() >= with.size() && _wcsnicmp(request.target.c_str(), with.data(), with.size()) == 0;
    };
    for (const auto& [flyout, page] : kInstead)
        if (starts(flyout)) {
            LaunchRequest instead = request;
            instead.target = page;
            return instead;
        }
    std::wstring_view app = request.target;
    app.remove_prefix(app.find_last_of(L'\\') == std::wstring_view::npos ? 0 : app.find_last_of(L'\\') + 1);
    if (starts(kAddress) || (app.size() > kApp.size() && _wcsnicmp(app.data(), kApp.data(), kApp.size()) == 0))
        return request;
    return std::nullopt;
}

bool PlainSettingsAddress(const std::wstring& target)
{
    constexpr std::wstring_view kSigns = L":-_.?=&%";
    const auto plain = [&](wchar_t c) { return c < 128 && (std::iswalnum(c) || kSigns.find(c) != std::wstring_view::npos); };
    return target.size() >= kAddress.size() && _wcsnicmp(target.c_str(), kAddress.data(), kAddress.size()) == 0 && std::ranges::all_of(target, plain);
}

bool ShowSettings(SettingsWorld& world)
{
    const auto wait = [&world](DWORD ms, auto done) {
        for (DWORD waited = 0; !done(); waited += kSettingsStepMs)
            if (waited >= ms || !world.Pause(kSettingsStepMs))
                return false;
        return true;
    };
    if (!wait(kSettingsShellMs, [&] { return world.ShellUp(); }))
        return false;
    for (int attempt = 0; attempt < int(std::size(kSettingsShowMs)); ++attempt) {
        if (!world.Showing())
            world.EndUnseen();
        world.Open(attempt);
        if (wait(kSettingsShowMs[attempt], [&] { return world.Showing(); })) {
            world.Raise();
            if (world.Pause(500)) // its page has come by now, and may have been put behind another window
                world.Raise();
            return true;
        }
        if (!world.Pause(0))
            return false;
    }
    return false;
}

bool ShowWindowsSettings(const LaunchRequest& request, HANDLE stop)
{
    RealSettings world(request, stop);
    const ULONGLONG from = GetTickCount64();
    const bool shown = ShowSettings(world);
    wchar_t shell[64] = {};
    if (const HWND window = GetShellWindow())
        GetClassNameW(window, shell, 64);
    Log(L"settings: %s after %llu ms (shell '%s', processes %zu, frames %zu)", shown ? L"shown" : L"not shown", GetTickCount64() - from, shell,
        ProcessesNamed(kProgram).size(), ProcessesNamed(L"ApplicationFrameHost.exe").size());
    return shown;
}

} // namespace wuyou
