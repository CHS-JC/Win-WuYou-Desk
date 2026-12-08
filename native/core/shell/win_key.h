// Pass the physical Windows key down to the next hook so third-party shortcuts
// can see it. If it comes up alone, mask the system Start menu and release the
// key before opening Atrium Start. Ordinary combinations stay physical, except
// the ones Atrium takes (Win+Space, Win+arrows): kept from Windows with their
// release, posted, and the Windows key's release masked (no Start menu).
#pragma once

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <mutex>
#include <string_view>
#include <vector>

namespace atrium {

enum class WinKeyUse { Alone, Forwarded, BarDigit, Taken };

// A key Atrium takes with the Windows key: posted as kWinTaken | its virtual key, kWinTakenShift with Shift held.
constexpr WPARAM kWinTaken = 0x10000, kWinTakenShift = 0x20000;

inline bool IsShiftKey(DWORD vk) { return vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT; }
inline bool IsArrowKey(DWORD vk) { return vk == VK_LEFT || vk == VK_RIGHT || vk == VK_UP || vk == VK_DOWN; }

struct WinKeyAction {
    bool swallow = false, notify = false, maskRelease = false;
    WPARAM notifyParam = 0;
};

struct WinKeyState {
    DWORD key = 0, digit = 0;
    DWORD taken = 0;      // the key Atrium took: its repeats and release are kept from Windows too
    bool shifted = false; // Shift went with the Windows key (a Win+Shift tap is not Win alone)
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

// A Win chord Atrium took and then leaves to Windows after all: sent again as Atrium's own keys (the
// hook lets them through), with the Windows key around it if it is up by now, and Shift if asked.
void ReplayWinChord(DWORD vk, bool shift);

inline bool IsWindowsKey(DWORD vk) { return vk == VK_LWIN || vk == VK_RWIN; }

// Ignore the current key-up when checking for stale state: the low-level hook
// runs before Windows applies that event to its asynchronous key state.
inline bool LostWindowsKey(const WinKeyState& s, DWORD vk, bool down, bool winAsyncDown) { return s.key != 0 && (vk != s.key || down) && !winAsyncDown; }

// `modified`: Ctrl or Alt with a fresh Windows key or a digit, Shift too with a digit. `take` (a key down with the
// Windows key held): what to post if Atrium takes this key (0: it does not). `shiftDown`: Shift held as the Windows
// key goes down.
inline WinKeyAction StepWinKey(WinKeyState& s, DWORD vk, bool down, bool winAsyncDown, bool passThrough, bool modified, bool injected, bool alone, bool numbers,
                               WPARAM take = 0, bool shiftDown = false)
{
    const bool win = IsWindowsKey(vk);
    if (win && injected)
        return {};
    if (LostWindowsKey(s, vk, down, winAsyncDown))
        s = {};
    if (s.digit && vk != s.digit && (!s.key || (!win && down)))
        s.digit = 0;
    if (s.taken && vk != s.taken && (!s.key || (!win && down)))
        s.taken = 0;
    if (win && down) {
        if (!s.key) {
            s.key = vk;
            s.shifted = shiftDown;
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
        const bool notify = alone && s.use == WinKeyUse::Alone && !s.shifted;
        s.shifted = false;
        return {.notify = notify, .maskRelease = notify || s.use == WinKeyUse::BarDigit || s.use == WinKeyUse::Taken};
    }
    if (s.digit && vk == s.digit && !injected) {
        if (!down)
            s.digit = 0;
        return {.swallow = true};
    }
    if (s.taken && vk == s.taken && !injected) { // its repeats, and its release (also after the Windows key's)
        if (!down)
            s.taken = 0;
        return {.swallow = true};
    }
    if (!down || !s.key || s.use == WinKeyUse::Forwarded)
        return {};
    if (IsShiftKey(vk) && !injected) { // Shift on its own leaves the chord open (Win+Shift+Space, Win+Shift+arrow)
        s.shifted = true;
        return {};
    }
    if (take && !injected) {
        s.use = WinKeyUse::Taken;
        s.taken = vk;
        return {.swallow = true, .notify = true, .notifyParam = take};
    }
    if (numbers && vk >= '0' && vk <= '9' && !modified && !s.shifted && !injected) {
        s.use = WinKeyUse::BarDigit;
        s.digit = vk;
        return {.swallow = true, .notify = true, .notifyParam = vk == '0' ? 10 : WPARAM(vk - '0')};
    }
    // KwikPaste can consume the physical V before Atrium sees it. Its Start
    // suppression key is also a non-Win key and cancels a pending solo tap here.
    s.use = WinKeyUse::Forwarded;
    return {};
}

class WinKey {
public:
    // Posts `msg` to `notify`: wParam 0 when the Windows key was pressed alone
    // (if `alone`), 1..10 for Win + 1..9, 0 (if `numbers`), kWinTaken | key for a key taken (SetSpace, SetArrowMonitors).
    WinKey(HWND notify, UINT msg, bool alone, bool numbers);
    ~WinKey();
    WinKey(const WinKey&) = delete;
    WinKey& operator=(const WinKey&) = delete;
    // While Atrium's Start menu is open, the Windows key toggles it even if an elevated window still holds focus.
    void SetStartMenuOpen(bool open);
    // Win+Space (and Win+Shift+Space) taken: Atrium switches the input language itself.
    void SetSpace(bool on) { space_.store(on, std::memory_order_release); }
    // Win+arrows (with Shift too) taken while the window in front is on one of these displays (Stage Manager's).
    void SetArrowMonitors(std::vector<HMONITOR> monitors)
    {
        const std::lock_guard l(arrowLock_);
        arrowMonitors_ = std::move(monitors);
    }

private:
    static bool OnKey(void* context, DWORD vk, DWORD scan, bool extended, bool down, bool injected, ULONG_PTR extraInfo);
    HWND notify_;
    UINT msg_;
    bool TakesArrows(HWND front);
    bool alone_, numbers_;
    std::atomic<bool> startMenuOpen_{false};
    std::atomic<bool> space_{false};
    std::mutex arrowLock_;
    std::vector<HMONITOR> arrowMonitors_;
    WinKeyState state_;
    int keyToken_ = 0; // the shared hook's registration
};

} // namespace atrium
