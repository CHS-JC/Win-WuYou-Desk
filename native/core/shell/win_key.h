// Pass the physical Windows key down to the next hook so third-party shortcuts
// can see it. If it comes up alone, mask the system Start menu and release the
// key before opening WuYou Start. Ordinary combinations stay physical.
#pragma once

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <string_view>

namespace wuyou {

enum class WinKeyUse { Alone, Forwarded, BarDigit };

struct WinKeyAction {
    bool swallow = false, notify = false, maskRelease = false;
    WPARAM notifyParam = 0;
};

struct WinKeyState {
    DWORD key = 0, digit = 0;
    WinKeyUse use = WinKeyUse::Alone;
};

inline bool AsciiEqualIgnoreCase(std::wstring_view a, std::wstring_view b)
{
    if (a.size() != b.size())
        return false;
    auto lower = [](wchar_t c) { return (c >= L'A' && c <= L'Z') ? wchar_t(c + (L'a' - L'A')) : c; };
    for (size_t i = 0; i < a.size(); ++i) {
        if (lower(a[i]) != lower(b[i]))
            return false;
    }
    return true;
}

inline bool IsSystemStartMenuProcessName(std::wstring_view name)
{
    constexpr std::array<std::wstring_view, 4> kNames = {
        L"StartMenuExperienceHost.exe",
        L"SearchHost.exe",
        L"SearchApp.exe",
        L"SearchUI.exe",
    };
    return std::ranges::any_of(kNames, [name](std::wstring_view target) { return AsciiEqualIgnoreCase(name, target); });
}

bool IsSystemStartMenuWindow(HWND window);
// Windows' own Task View, as Win+Tab opens it with winTabOverview off (its virtual desktops): the keys sent as
// WuYou's own, which no hook of WuYou's keeps. A Windows key held now is used as it is.
void OpenSystemTaskView();

inline bool IsWindowsKey(DWORD vk) { return vk == VK_LWIN || vk == VK_RWIN; }

// The notification's wParam for Win+Tab (winTabOverview): WuYou's overview of the windows.
constexpr WPARAM kWinTabParam = 11;
// And for Win+E (filesExplorer): a window of the file manager in use.
constexpr WPARAM kWinFilesParam = 12;
// And for Win+Space, with Shift the other way round, while Explorer is closed (LayoutSwitch).
constexpr WPARAM kWinLayoutParam = 13, kWinLayoutBackParam = 14;

// Ignore the current key-up when checking for stale state: the low-level hook
// runs before Windows applies that event to its asynchronous key state.
inline bool LostWindowsKey(const WinKeyState& s, DWORD vk, bool down, bool winAsyncDown) { return s.key != 0 && (vk != s.key || down) && !winAsyncDown; }

inline WinKeyAction StepWinKey(WinKeyState& s, DWORD vk, bool down, bool winAsyncDown, bool passThrough, bool modified, bool injected, bool alone, bool numbers,
                               bool tab = false, bool files = false, bool layouts = false, bool back = false)
{
    const bool win = IsWindowsKey(vk);
    if (win && injected)
        return {};
    if (LostWindowsKey(s, vk, down, winAsyncDown))
        s = {};
    if (s.digit && vk != s.digit && (!s.key || (!win && down)))
        s.digit = 0;
    if (win && down) {
        if (!s.key) {
            s.key = vk;
            s.use = passThrough || modified ? WinKeyUse::Forwarded : WinKeyUse::Alone;
        } else if (vk != s.key) {
            s.use = WinKeyUse::Forwarded;
        }
        return {};
    }
    if (win) {
        if (vk != s.key)
            return {};
        s.key = 0;
        const bool notify = alone && s.use == WinKeyUse::Alone;
        return {.notify = notify, .maskRelease = notify || s.use == WinKeyUse::BarDigit};
    }
    if (s.digit && vk == s.digit && !injected) {
        if (!down)
            s.digit = 0;
        return {.swallow = true};
    }
    // Before the rest, for the Shift of Win+Shift+Space has made it an ordinary combination already.
    if (layouts && vk == VK_SPACE && down && s.key && !modified && !injected) {
        s.use = WinKeyUse::BarDigit;
        s.digit = vk;
        return {.swallow = true, .notify = true, .notifyParam = back ? kWinLayoutBackParam : kWinLayoutParam};
    }
    if (!down || !s.key || s.use == WinKeyUse::Forwarded)
        return {};
    if (numbers && vk >= '0' && vk <= '9' && !modified && !injected) {
        s.use = WinKeyUse::BarDigit;
        s.digit = vk;
        return {.swallow = true, .notify = true, .notifyParam = vk == '0' ? 10 : WPARAM(vk - '0')};
    }
    // Win+Tab: kept from Windows (its Task View) as Win + a digit is, the Windows key's release masked.
    if (tab && vk == VK_TAB && !modified && !injected) {
        s.use = WinKeyUse::BarDigit;
        s.digit = vk;
        return {.swallow = true, .notify = true, .notifyParam = kWinTabParam};
    }
    if (files && vk == 'E' && !modified && !injected) {
        s.use = WinKeyUse::BarDigit;
        s.digit = vk;
        return {.swallow = true, .notify = true, .notifyParam = kWinFilesParam};
    }
    // KwikPaste can consume the physical V before WuYou sees it. Its Start
    // suppression key is also a non-Win key and cancels a pending solo tap here.
    s.use = WinKeyUse::Forwarded;
    return {};
}

class WinKey {
public:
    // Posts `msg` to `notify`: wParam 0 when the Windows key was pressed alone
    // (if `alone`), 1..10 for Win + 1..9, 0 (if `numbers`), kWinTabParam for Win+Tab (if `tab`),
    // kWinFilesParam for Win+E (if `files`).
    WinKey(HWND notify, UINT msg, bool alone, bool numbers, bool tab = false, bool files = false);
    ~WinKey();
    WinKey(const WinKey&) = delete;
    WinKey& operator=(const WinKey&) = delete;
    // While WuYou's Start menu is open, the Windows key toggles it even if an elevated window still holds focus.
    void SetStartMenuOpen(bool open);
    // Win+Space is WuYou's (kWinLayoutParam): Explorer, whose it is, is closed.
    void SetLayouts(bool own);

private:
    static bool OnKey(void* context, DWORD vk, DWORD scan, bool extended, bool down, bool injected, ULONG_PTR extraInfo);
    HWND notify_;
    UINT msg_;
    bool alone_, numbers_, tab_, files_;
    std::atomic<bool> startMenuOpen_{false}, layouts_{false};
    WinKeyState state_;
    int keyToken_ = 0; // the shared hook's registration
};

} // namespace wuyou
