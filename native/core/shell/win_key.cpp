#include "shell/win_key.h"

#include "log.h"
#include "shell/keyboard_hook.h"
#include "shell/process_integrity.h"

#include <dwmapi.h>
#include <winrt/base.h>

#include <iterator>

namespace atrium {

namespace {

INPUT Key(DWORD vk, DWORD scan, bool extended)
{
    INPUT i{};
    i.type = INPUT_KEYBOARD;
    i.ki.wVk = WORD(vk);
    i.ki.wScan = WORD(scan);
    i.ki.dwFlags = extended ? KEYEVENTF_EXTENDEDKEY : 0;
    i.ki.dwExtraInfo = kAtriumSyntheticKey;
    return i;
}

} // namespace

void ReplayWinSpace(bool shift)
{
    const bool winUp = ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) == 0;
    const bool shiftUp = shift && (GetAsyncKeyState(VK_SHIFT) & 0x8000) == 0;
    INPUT keys[8]{};
    UINT n = 0;
    auto add = [&](DWORD key, bool ext, bool up) {
        keys[n] = Key(key, MapVirtualKeyW(UINT(key), MAPVK_VK_TO_VSC), ext);
        if (up)
            keys[n].ki.dwFlags |= KEYEVENTF_KEYUP;
        ++n;
    };
    if (winUp)
        add(VK_LWIN, true, false);
    if (shiftUp)
        add(VK_LSHIFT, false, false);
    add(VK_SPACE, false, false);
    add(VK_SPACE, false, true);
    if (shiftUp)
        add(VK_LSHIFT, false, true);
    if (winUp)
        add(VK_LWIN, true, true);
    SendInput(n, keys, sizeof(INPUT));
}

bool IsSystemStartMenuWindow(HWND window)
{
    if (!window || !IsWindowVisible(window))
        return false;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0)
        return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (!pid || pid == GetCurrentProcessId())
        return false;
    winrt::handle proc{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)};
    if (!proc)
        return false;
    wchar_t path[MAX_PATH * 4];
    DWORD len = DWORD(std::size(path));
    if (!QueryFullProcessImageNameW(proc.get(), 0, path, &len) || len == 0)
        return false;
    std::wstring_view full(path, len);
    const size_t slash = full.find_last_of(L"\\/");
    const std::wstring_view base = slash == std::wstring_view::npos ? full : full.substr(slash + 1);
    return IsSystemStartMenuProcessName(base);
}

WinKey::WinKey(HWND notify, UINT msg, bool alone, bool numbers)
    : notify_(notify),
      msg_(msg),
      alone_(alone),
      numbers_(numbers),
      keyToken_(KeyboardHook::Instance().Add(&WinKey::OnKey, this))
{
    Log(L"winkey: watching the Windows key (%s%s%s)", alone_ ? L"start menu" : L"", alone_ && numbers_ ? L", " : L"", numbers_ ? L"Win + digits" : L"");
}

WinKey::~WinKey() { KeyboardHook::Instance().Remove(keyToken_); }

void WinKey::SetStartMenuOpen(bool open) { startMenuOpen_.store(open, std::memory_order_release); }

bool WinKey::OnKey(void* context, DWORD vk, DWORD scan, bool extended, bool down, bool injected, ULONG_PTR extraInfo)
{
    auto* self = static_cast<WinKey*>(context);
    if (!self || extraInfo == kAtriumSyntheticKey || (injected && IsWindowsKey(vk)))
        return false;
    WinKeyState& state = self->state_;
    const bool winAsync = state.key != 0 && (vk != state.key || down) && (GetAsyncKeyState(int(state.key)) & 0x8000) != 0;
    const bool freshWin = IsWindowsKey(vk) && down && (!state.key || LostWindowsKey(state, vk, down, winAsync));
    const bool startOpen = self->startMenuOpen_.load(std::memory_order_acquire);
    const HWND fg = (freshWin && !startOpen) ? GetForegroundWindow() : nullptr;
    const bool passThrough = fg != nullptr && (WindowHasHigherIntegrity(fg) || IsSystemStartMenuWindow(fg));
    const bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0, ctrlAlt = ((GetAsyncKeyState(VK_CONTROL) | GetAsyncKeyState(VK_MENU)) & 0x8000) != 0;
    const bool digit = down && state.key && vk >= '0' && vk <= '9';
    const bool modified = (freshWin && ctrlAlt) || (digit && (shift || ctrlAlt));
    // Win+Space, Shift too (not Ctrl or Alt).
    WPARAM take = 0;
    if (down && !injected && vk == VK_SPACE && state.key && state.use != WinKeyUse::Forwarded && !ctrlAlt && self->space_.load(std::memory_order_acquire))
        take = kWinTaken | vk | (shift ? kWinTakenShift : 0);
    const WinKeyAction action = StepWinKey(state, vk, down, winAsync, passThrough, modified, injected, self->alone_, self->numbers_, take, freshWin && shift);
    if (action.maskRelease) {
        // Keep the placeholder and release in a single batch. If Windows blocks
        // SendInput (for example after a focus change), pass the physical release.
        constexpr DWORD kMenuMaskKey = 0xE8;
        INPUT keys[] = {Key(kMenuMaskKey, 0, false), Key(kMenuMaskKey, 0, false), Key(vk, scan, extended)};
        keys[1].ki.dwFlags |= KEYEVENTF_KEYUP;
        keys[2].ki.dwFlags |= KEYEVENTF_KEYUP;
        if (SendInput(3, keys, sizeof(INPUT)) != 3)
            return false;
    }
    if (action.notify)
        PostMessageW(self->notify_, self->msg_, action.notifyParam, 0);
    return action.swallow || action.maskRelease;
}

} // namespace atrium
