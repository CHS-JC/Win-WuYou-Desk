// Alt+Tab, Atrium's own (altTabSwitcher): while Alt is held, Tab (Shift+Tab back) steps through the open
// windows in Atrium's switcher (WindowSwitcher) instead of Windows' own; releasing Alt switches. The keys
// pressed while switching never reach the app in front (Alt+F would open its File menu), nor do their
// releases; a key already down before passes as it was. One placeholder key (the menu mask key) is sent as
// switching begins, so that neither the Alt release (the app's menu bar) nor Alt+Shift (the input language)
// acts on the app. Windows keeps its own Alt+Tab when the app in front runs as administrator or fills its
// screen (a game), and with Ctrl or the Windows key held (its sticky switcher, Task View).
#pragma once

#include <windows.h>

#include <bitset>

namespace atrium {

// What a key asks of the switcher (the posted message's wParam).
enum class SwitchCommand : unsigned {
    None,
    Begin,     // Alt+Tab: the window before the one in front
    BeginBack, // Alt+Shift+Tab: the last window
    Next,
    Previous,
    Left,
    Right,
    Up,
    Down,
    Commit, // Alt released, Enter or Space: to the chosen window
    Cancel, // Esc: back to the window in front
    Close,  // Delete: the chosen window is asked to close
};

struct SwitchKeyAction {
    bool swallow = false, mask = false;
    SwitchCommand command = SwitchCommand::None;
};

struct SwitchKeyState {
    bool alt = false;      // Alt is down, as this hook saw it
    bool active = false;   // switching: Tab came with Alt held
    bool shift = false;    // Shift is down (also one kept from the app, which Windows never saw)
    std::bitset<256> held; // keys whose press was kept from the app: so is their release
};

inline bool IsAltKey(DWORD vk) { return vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU; }
inline bool IsShiftKey(DWORD vk) { return vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT; }
// Passed on while switching too: the Windows key's own hook (WinKey) may keep its release, which would leave
// it held here; Ctrl after Alt is no shortcut in an app.
inline bool IsPassedModifier(DWORD vk) { return vk == VK_LWIN || vk == VK_RWIN || vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL; }

// One key, as the low-level hook sees it. `altAsync`: Windows holds Alt down (a release this hook missed, as
// when Windows dropped it for a while, ends the switching); `passToWindows`: Alt+Tab is Windows' this time.
inline SwitchKeyAction StepSwitchKey(SwitchKeyState& s, DWORD vk, bool down, bool injected, bool altAsync, bool passToWindows)
{
    if (vk >= s.held.size())
        return {};
    if (s.alt && !IsAltKey(vk) && !altAsync) {
        s.alt = s.active = false; // its release went by unseen: WindowSwitcher's own watch switches
    }
    if (IsShiftKey(vk))
        s.shift = down;
    if (IsAltKey(vk)) {
        if (down) {
            s.alt = !injected || s.alt;
            return {};
        }
        s.alt = false;
        if (!s.active)
            return {};
        s.active = false;
        // The release itself goes on: after the placeholder it is no menu key to the app.
        return {.command = SwitchCommand::Commit};
    }
    if (!down) {
        if (!s.held[vk])
            return {};
        s.held[vk] = false;
        return {.swallow = true};
    }
    if (!s.active) {
        s.held[vk] = false; // pressed where the app sees it: so is its release (one missed here is forgotten)
        if (vk != VK_TAB || !s.alt || injected || passToWindows)
            return {};
        s.active = true;
        s.held[vk] = true;
        return {.swallow = true, .mask = true, .command = s.shift ? SwitchCommand::BeginBack : SwitchCommand::Begin};
    }
    if (injected || IsPassedModifier(vk))
        return {}; // another program's keys; Ctrl and Win as they are
    s.held[vk] = true;
    SwitchCommand c = SwitchCommand::None;
    switch (vk) {
    case VK_TAB: c = s.shift ? SwitchCommand::Previous : SwitchCommand::Next; break;
    case VK_LEFT: c = SwitchCommand::Left; break;
    case VK_RIGHT: c = SwitchCommand::Right; break;
    case VK_UP: c = SwitchCommand::Up; break;
    case VK_DOWN: c = SwitchCommand::Down; break;
    case VK_RETURN:
    case VK_SPACE: c = SwitchCommand::Commit; break;
    case VK_ESCAPE: c = SwitchCommand::Cancel; break;
    case VK_DELETE: c = SwitchCommand::Close; break;
    default: break;
    }
    if (c == SwitchCommand::Commit || c == SwitchCommand::Cancel)
        s.active = false; // Tab again, Alt still held, begins again
    return {.swallow = true, .command = c};
}

class SwitchKey {
public:
    // Posts `msg` to `notify` with a SwitchCommand in wParam.
    SwitchKey(HWND notify, UINT msg);
    ~SwitchKey();
    SwitchKey(const SwitchKey&) = delete;
    SwitchKey& operator=(const SwitchKey&) = delete;

private:
    static bool OnKey(void* context, DWORD vk, DWORD scan, bool extended, bool down, bool injected, ULONG_PTR extraInfo);
    HWND notify_;
    UINT msg_;
    SwitchKeyState state_;
    int keyToken_ = 0;
};

// The app in front keeps Windows' Alt+Tab: it runs as administrator (keys sent to it are dropped), or it
// fills its screen with no frame (a game or a video, which Windows' switcher minimizes as it goes).
bool KeepsSystemSwitcher(HWND foreground);

} // namespace atrium
