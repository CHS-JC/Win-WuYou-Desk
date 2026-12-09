#include "shell/switch_key.h"

#include "log.h"
#include "shell/keyboard_hook.h"
#include "shell/process_integrity.h"

#include <cwchar>
#include <iterator>

namespace atrium {

namespace {

constexpr DWORD kMenuMaskKey = 0xE8; // unassigned: no app acts on it (win_key.cpp masks the Windows key so)

INPUT Key(DWORD vk, bool up)
{
    INPUT i{};
    i.type = INPUT_KEYBOARD;
    i.ki.wVk = WORD(vk);
    i.ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
    i.ki.dwExtraInfo = kAtriumSyntheticKey;
    return i;
}

bool Down(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

bool IsDesktop(HWND window)
{
    wchar_t cls[16] = {};
    GetClassNameW(window, cls, int(std::size(cls)));
    return window == GetShellWindow() || wcscmp(cls, L"WorkerW") == 0 || wcscmp(cls, L"Progman") == 0;
}

} // namespace

bool KeepsSystemSwitcher(HWND foreground)
{
    DWORD pid = 0;
    if (!foreground || !GetWindowThreadProcessId(foreground, &pid) || pid == GetCurrentProcessId())
        return false; // Atrium's own (Launchpad fills the screen too)
    if (WindowHasHigherIntegrity(foreground))
        return true;
    // Full screen with no frame: a game (exclusive ones show nothing over them) or a video.
    RECT r{};
    MONITORINFO mi{sizeof(mi)};
    const LONG_PTR style = GetWindowLongPtrW(foreground, GWL_STYLE);
    return (style & WS_CAPTION) != WS_CAPTION && GetWindowRect(foreground, &r) &&
           GetMonitorInfoW(MonitorFromWindow(foreground, MONITOR_DEFAULTTONEAREST), &mi) && r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top &&
           r.right >= mi.rcMonitor.right && r.bottom >= mi.rcMonitor.bottom && !IsDesktop(foreground);
}

SwitchKey::SwitchKey(HWND notify, UINT msg) : notify_(notify), msg_(msg), keyToken_(KeyboardHook::Instance().Add(&SwitchKey::OnKey, this))
{
    Log(L"switcher: Alt+Tab is Atrium's");
}

SwitchKey::~SwitchKey() { KeyboardHook::Instance().Remove(keyToken_); }

bool SwitchKey::OnKey(void* context, DWORD vk, DWORD, bool, bool down, bool injected, ULONG_PTR extraInfo)
{
    auto* self = static_cast<SwitchKey*>(context);
    if (!self || extraInfo == kAtriumSyntheticKey)
        return false;
    SwitchKeyState& state = self->state_;
    const bool altAsync = !state.alt || IsAltKey(vk) || Down(VK_MENU); // asked only while it matters
    // Asked only as switching would begin: the foreground window and its process, the other modifiers.
    bool system = false;
    if (vk == VK_TAB && down && state.alt && !state.active && !injected)
        system = Down(VK_CONTROL) || Down(VK_LWIN) || Down(VK_RWIN) || KeepsSystemSwitcher(GetForegroundWindow());
    const SwitchKeyAction action = StepSwitchKey(state, vk, down, injected, altAsync, system);
    if (action.mask) {
        INPUT keys[] = {Key(kMenuMaskKey, false), Key(kMenuMaskKey, true)};
        SendInput(2, keys, sizeof(INPUT));
    }
    if (action.command != SwitchCommand::None)
        PostMessageW(self->notify_, self->msg_, WPARAM(action.command), 0);
    return action.swallow;
}

} // namespace atrium
